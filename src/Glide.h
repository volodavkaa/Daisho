#pragma once
#include "RearBelt.h"

namespace daisho::glide {
// Крок таблиці HKX, незалежний від частоти оновлення екрана.
// Обидва скелети мають однаковий порядок 1H draw, sheathe, 2H draw, sheathe.
inline constexpr int keysPerSecond(int id) { return (id&3)==1 ? 178 : 120; }
inline constexpr float keysPerMs(int id) { return keysPerSecond(id)/1000.f; }
// Кінець контакту долоні з піхвами після посадки. Не чекаємо на idle.
inline constexpr float releaseKeys=26.f;
// Базові ознаки виміряні від NPC Pelvis. Перша поправка рухає одну групу,
// друга зміщує тільки видиму модель у цій групі до контакту з WEAPON.
struct Track {
    rear::Clip clip;
    std::span<const rear::Mount> slide;
};
#include "GlideData.inl"
#include "GlideUpper.inl"
static_assert(std::size(tracks)==std::size(armPoses));

// Поза, частота ключів та момент відпускання належать тому самому набору кліпів.
struct MotionSet {
    std::span<const Track,8> clips;
    std::span<const std::span<const rear::Features>,8> upper;
    float (*frequency)(int);
    float release;
    int settleTail=13;
    int stalledReturnMs=0;
    float firstDrawResidual=1.f;
    bool freeFlight=false;
};
inline constexpr MotionSet hipSet{tracks,armPoses,[](int n){ return float(keysPerSecond(n)); },releaseKeys};

struct Frame {
    rear::Mount mount{}, slide{};
    Attachment attachment = Attachment::unknown;
    float index = -1.f;
    bool bridged{};
    bool matched() const { return index>=0.f; }
};

inline Frame frameAt(const Track& track, const rear::Sample& pos, float confidence) {
    if (!pos.matched() || confidence<.5f) return {};
    const bool draw = !track.slide.empty();
    Frame out{pos.mount, {}, draw == pos.transferred() ? Attachment::hand : Attachment::belt, pos.frame};
    if (draw && !pos.transferred()) {
        const auto i = static_cast<unsigned>(pos.frame);
        const auto& a = track.slide[i];
        const auto& b = track.slide[i+1];
        const auto t = pos.frame-i;
        for (int j=0; j<3; ++j)
            out.slide.position[j] = confidence*std::lerp(a.position[j], b.position[j], t);
        for (int j=0; j<4; ++j)
            out.slide.rotation[j] = std::lerp(out.slide.rotation[j], std::lerp(a.rotation[j], b.rotation[j], t), confidence);
    }
    return out;
}

inline Frame sample(const Track& track, const rear::Features& actual,
                    std::span<const rear::Features> alternate = {}) {
    float confidence = 0.f;
    const auto pos = rear::sample(track.clip, actual, &confidence, alternate);
    return frameAt(track,pos,confidence);
}

class Tracker {
    Item item = Item::none;
    Pose motion = Pose::down;
    std::int64_t start{}, seen{};
    Frame last{};
    bool finished{}, crossed{}, progressed{}, timedOut{};
    float rate{}, high{}, releaseKey{};
    int advances{};
    std::int64_t progressAt{};
    float reference{};
    std::int64_t referenceAt{};
    std::int64_t revertedAt=-1, downAt=-1, seatedAt=-1;
    rear::Features lastUpper{};
    bool haveUpper{};
    int rejected{};
    float shownKey=-1.f;

    static Frame at(const Track& track, float pos) {
        const int index=std::min(int(pos),int(track.clip.keys.size())-2);
        return frameAt(track,rear::interpolate(track.clip,index,pos-index,1.f),1.f);
    }

    // Під час ходьби дві різні фази можуть давати майже однакове
    // положення зап'ястка. Звіряємо другу руку та напрямок вузла.
    static float residual(std::span<const rear::Features> keys, const rear::Features& actual, float pos,
                          std::span<const rear::Key> pelvis={}) {
        const int i=std::min(int(pos),int(keys.empty()?pelvis.size():keys.size())-2);
        const auto& a=keys.empty()?pelvis[i].pose:keys[i];
        const auto& b=keys.empty()?pelvis[i+1].pose:keys[i+1];
        float sum=0;
        for (int j=0;j<9;++j) {
            const float d=std::lerp(a.v[j],b.v[j],pos-i)-actual.v[j];
            sum+=d*d;
        }
        return sum;
    }

    // Прогноз тільки для короткого провалу між впізнаними позами.
    // Не продовжує вік останнього виміру та не змінює прив'язку за таймером.
    Frame bridge(const Track& track, std::int64_t gap) const {
        if (advances<2 || (!crossed && last.index>=track.clip.contact)) {
            auto held=last;
            held.bridged=true;
            return held;
        }
        const float limit=crossed ? float(track.clip.keys.size()-1) : track.clip.contact-.01f;
        const float pos=std::min(limit,last.index+rate*float(gap));
        auto point=at(track,pos);
        point.bridged=true;
        if (crossed) {
            point.attachment=last.attachment;
            point.slide={};
        }
        return point;
    }
public:
    bool tracking() const { return member(item) && !finished; }
    bool busy(Item which) const { return which==item && tracking() && last.matched(); }
    bool blocks(Item which, Pose pose) const {
        if (!busy(which)) return false;
        // Не чекаємо решту нерухомих ключів, коли гра вже підтвердила
        // стан, а ліва рука й активні піхви завершили рух.
        if (!crossed || last.mount.moved() || last.slide.moved()) return true;
        if (motion==Pose::lowering && pose==Pose::down) return last.index<releaseKey;
        return true;
    }
    bool returning(Item which) const { return which==item && tracking() && motion==Pose::lowering; }
    Pose direction() const { return motion; }
    int outliers() const { return rejected; }

    Frame step(Item which, Pose pose, bool female, std::int64_t now, const rear::Features* actual,
               const rear::Features* upper=nullptr, bool marker=false, Attachment native=Attachment::unknown,
               const MotionSet& set=hipSet) {
        auto point=observe(which,pose,female,now,actual,upper,marker,native,set);
        // Після пропуску прогноз інколи на кілька ключів випереджає кисть.
        // У Pauldron не відмотуємо видиму модель. Не підміняємо останню
        // виміряну позу, мітку передачі чи таймер очікування для G.
        if (set.freeFlight && motion==Pose::lowering && point.matched()) {
            shownKey=std::max(point.index,shownKey);
            point.index=shownKey;
        }
        return point;
    }

private:
    Frame observe(Item which, Pose pose, bool female, std::int64_t now, const rear::Features* actual,
                  const rear::Features* upper, bool marker, Attachment native, const MotionSet& set) {
        const bool transition = pose==Pose::drawing || pose==Pose::lowering;
        // Короткий kDrawn під час вкладання не означає нове діставання.
        // Довге повернення до kDrawn є скасуванням. Рушій зберігає контроль.
        const bool reverting=returning(which) && pose==Pose::up;
        if (!reverting) revertedAt=-1;
        else if (revertedAt<0) revertedAt=now;
        const bool grace=reverting && (crossed || progressed || marker) &&
                         now>=revertedAt && now-revertedAt<=125;
        if (!member(which) || !actual || (!transition && !grace && (which!=item || !tracking() ||
            pose!=(motion==Pose::drawing ? Pose::up : Pose::down)))) {
            const bool cancelled=reverting && crossed;
            *this = {};
            if (cancelled && actual) return {{},{},Attachment::hand};
            return {};
        }
        if (transition && (which!=item || motion!=pose)) {
            *this = {};
            item = which;
            motion = pose;
            start = referenceAt = progressAt = now;
        }
        if (finished && !timedOut) return {};
        if (!finished && (now<start || now-start>6000)) {
            timedOut = !crossed && transition && now>=start;
            finished = true;
            return {};
        }
        if (grace && !marker) {
            auto held=last;
            held.bridged=true;
            held.attachment=crossed ? Attachment::belt : Attachment::hand;
            return held;
        }
        if (upper) actual=upper;
        for (const auto v : actual->v)
            if (!std::isfinite(v)) { last = {}; advances=0; return {}; }
        const bool draw = motion==Pose::drawing;
        const auto id=4*int(female)+2*int(item==Item::two)+int(!draw);
        const auto& track = set.clips[id];
        // Обидва рухи R2 потребують вимірів від Spine2.
        // Скасований Catch може перейти відразу в kSheathed через один
        // кадр kSheathing без початку Pauldron. Не показуємо модель у руці.
        const bool cancelledDraw=set.freeFlight && !draw && pose==Pose::down &&
            !crossed && !progressed && !last.matched() && high==0.f;
        if (track.clip.keys.size()<2 || (set.freeFlight && !upper) || cancelledDraw) {
            *this={};
            return {};
        }
        // За незмінної пози вже посаджених піхов граф іноді не доходить
        // до idle. Завершити можна лише після kSheathed та самої передачі.
        if (!draw && crossed && pose==Pose::down && downAt>=0 && seatedAt>=0 &&
            now-std::max(downAt,seatedAt)>=225 && now-progressAt>=125 && !last.mount.moved()) {
            finished=true;
            return {{},{},Attachment::belt};
        }
        auto point = upper ? sample(track,*actual,set.upper[id]) : sample(track,*actual);
        if (timedOut) {
            // Після зовнішньої сцени kDrawing може залишитися тим самим.
            // Початок нового кліпу впізнаємо лише за його ранніми позами.
            if (!point.matched() || point.index>24.f) return {};
            *this={};
            item=which;
            motion=pose;
            start=referenceAt=progressAt=now;
        }
        const auto gap=now-seen;
        const bool known=advances>=2;
        if (pose!=Pose::down) downAt=-1;
        else if (downAt<0) downAt=now;
        const auto contactKey=track.clip.contact;
        // Остання поза попереднього кліпу або рух під час бігу можуть
        // збігтися з кінцем кліпу ще на першому оновленні. Перевіряємо
        // до запису опорної пози та до зміни прив'язки, навіть після втрати кадрів.
        const float perMs=set.frequency(id)/1000.f;
        const float maxRate=perMs*2.f;
        const float ceiling=last.matched() ? last.index+5.f+maxRate*float(gap) :
            high+12.f+maxRate*float(now-progressAt);
        const float guess=reference+perMs*float(now-referenceAt);
        // R2. Під час перехоплення дві далекі фази можуть мати однакову
        // позу. Після впізнаного початку звіряємо обидві кисті також у
        // прогнозованій точці. Це допомагає при домішці кроку до плеча.
        if (set.freeFlight && upper && last.matched() && gap>=0 && guess>=last.index &&
            guess<=ceiling && guess<float(track.clip.keys.size()-1)) {
            const auto keys=set.upper[id];
            const auto cost=residual(keys,*actual,guess);
            const bool precise=point.matched() && point.index>=last.index && point.index<=ceiling &&
                residual(keys,*actual,point.index)<.04f;
            if (cost<100.f && !precise && (crossed || progressed || guess<=contactKey))
                point=at(track,guess);
        }
        const auto plausible=[&] {
            return upper && guess>=0 && guess<=ceiling && guess<float(track.clip.keys.size()-1) &&
                std::abs(point.index-guess)<42.f && residual(set.upper[id],*actual,guess)<144.f;
        };
        if (point.matched() && point.index>ceiling) {
            // Дозволяємо приєднатися посеред руху, якщо обидві руки
            // точно збігаються з позою до контакту. Поза idle не підходить.
            const bool joining=now==start && !last.matched() && !progressed && point.index<=contactKey &&
                point.index>=contactKey-18 &&
                residual(upper ? set.upper[id] : std::span<const rear::Features>{},*actual,point.index,track.clip.keys)<.01f;
            if (!joining && !plausible()) { point={}; ++rejected; }
        }
        // Маркер після підтвердженого наближення обох рук переживає
        // накладання іншого руху. Час сам по собі модель не переносить.
        const bool near=last.matched() && gap>=0 && gap<=150 && last.index>=contactKey-18;
        const bool approaching=progressed && now>=progressAt && now-progressAt<=350 &&
            high>=contactKey-42 && std::abs(high+perMs*float(now-progressAt)-contactKey)<=14.f;
        bool confirmed=marker && !crossed && !point.matched() && (near || approaching);
        if (confirmed) {
            point=at(track,float(contactKey));
            reference=point.index;
            referenceAt=now;
        } else if (upper && point.matched()) {
            const float contact=float(track.clip.contact);
            const auto keys=set.upper[id];
            // На першому кадрі ходьба може зсунути майже нерухому стартову
            // позу. Не переносимо похибку на весь рух до маркера.
            const float tolerance=draw && now==start && !last.matched() && point.index<=12.f ?
                                  set.firstDrawResidual : 1.f;
            // Мітка саме цього переходу має перевагу лише біля контакту.
            // Ранні події іншої анімації не керують моделлю.
            confirmed=marker && !crossed && last.matched() && std::abs(point.index-contact)<=30 &&
                residual(keys,*actual,contact)<225.f;
            if (confirmed) {
                // Подія може надійти на один кадр пізніше за контакт.
                // Не відмотуємо точно розпізнану позу назад до мітки.
                if (set.freeFlight && guess>=contact && guess<=contact+12 && guess<=ceiling &&
                    residual(keys,*actual,guess)<100.f &&
                    (point.index<contact || residual(keys,*actual,point.index)>.04f))
                    point=at(track,guess);
                else if (point.index<contact || point.index>contact+(set.freeFlight ? 12.f : 6.f) ||
                    residual(keys,*actual,point.index)>1.f) point=at(track,contact);
                reference=point.index;
                referenceAt=now;
            } else if (haveUpper && last.matched() && gap>=0 &&
                       std::equal(std::begin(actual->v),std::end(actual->v),std::begin(lastUpper.v))) {
                // Застигла поза не може перейти через контакт лише за часом.
                point=last;
                referenceAt+=gap;
            } else if (point.index<=ceiling && residual(keys,*actual,point.index)<=(set.freeFlight ? .04f : tolerance)) {
                reference=point.index;
                referenceAt=now;
            } else {
                // Неоднозначна поза. Серед близьких кадрів віддаємо перевагу
                // фазі від останньої точної пози або мітки HKX.
                if (plausible()) point=at(track,guess);
            }
        }
        // Втрата зразка відрізняється від підтвердженої нерухомої пози.
        // За раннього kDrawn/kSheathed залишаємо час для мітки та не
        // скидаємо зміщення піхов і блокування G посеред переходу.
        const bool recent=progressed && now>=progressAt && now-progressAt<=350;
        if (!point.matched() && recent && last.matched() && gap>=0 && gap<=350)
            return bridge(track,gap);
        // Якщо гра вже підтвердила піхви, а змішана поза зупинилася
        // до контакту, не тримаємо модель у руці до таймауту трекера.
        if (!draw && !crossed && downAt>=0 && now-downAt>=175 && now-progressAt>=175 &&
            (!point.matched() || point.index<=high+.25f)) {
            finished=true;
            return {{},{},Attachment::belt};
        }
        if (last.matched() && gap>=0 && gap<=(known ? 150 : 75) &&
            !confirmed && (!point.matched() || point.index+.01f<last.index || point.index>ceiling))
            return bridge(track,gap);
        if (progressed && point.matched() && !confirmed && point.index+6.f<high) {
            point={};
            ++rejected;
        }
        if (!point.matched()) {
            if (!transition && now-start>700) finished = true;
            last = {};
            advances=0;
            // До відновлення пози не віддаємо видимість ранньому partClone.
            // Зберігаємо прив'язку, але не продовжуємо рух піхов наосліп.
            if (!finished && (crossed || now-start<=175 || recent))
                return {{},{},draw==crossed ? Attachment::hand : Attachment::belt};
            return {};
        }
        const auto target = draw ? Attachment::hand : Attachment::belt;
        // На перерваному поверненні змішана поза може пройти точку
        // контакту, хоча рушій і далі тримає предмет під WEAPON.
        if (!draw && !crossed && pose==Pose::lowering && native==Attachment::hand && !marker)
            point.attachment=Attachment::hand;
        if (point.attachment==target && !crossed) {
            crossed=true;
            if (!draw) {
                seatedAt=now;
                releaseKey=contactKey+set.release;
            }
        }
        if (crossed) {
            point.attachment=target;
            point.slide={};
        }
        if (last.matched() && gap>0 && gap<=200) {
            const float change=(point.index-last.index)/float(gap);
            if (change>.005f && change<=maxRate) {
                rate=advances ? std::lerp(rate,change,.3f) : change;
                if (advances<2) ++advances;
                progressed |= advances>=2;
            } else if (change<=0.f || change>maxRate) advances=0;
        } else advances=0;
        if (point.index>high+.25f) {
            high=point.index;
            progressAt=now;
        }
        // У W3 опора ще рухається після передачі моделі. Якщо граф змішав
        // решту кліпу з idle, не чекаємо шість секунд на останню позу.
        // Спершу потрібні і фактична передача, і підтвердження стану гри.
        if (set.stalledReturnMs && crossed && pose==(draw ? Pose::up : Pose::down) &&
            now-progressAt>=set.stalledReturnMs) {
            finished=true;
            return {{},{},target};
        }
        haveUpper=upper!=nullptr;
        if (upper) lastUpper=*upper;
        seen=now;
        last=point;
        // Змішування з idle може зупинити розпізнавання на нерухомому
        // хвості кліпу. Чекаємо підтвердження стану й завершення опори.
        const bool settled=!transition && crossed && !point.mount.moved() &&
            point.index>=float(track.clip.keys.size())-set.settleTail && now-progressAt>=175;
        if (point.index>=float(track.clip.keys.size()-3) || settled) finished=true;
        return point;
    }
};
}
