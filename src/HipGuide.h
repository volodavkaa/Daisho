#pragma once
#include "RearBelt.h"

namespace daisho::glide {
// Ключі Hip Cycle від нуля. Контакт із кистю та вихід кінчика
// відбуваються в різні моменти. Між ними модель рухається відносно піхов.
struct Guide {
    rear::Mount slide{};
    float weight{};
};

inline float ease(float x, float a, float b) {
    const float t=std::clamp((x-a)/(b-a),0.f,1.f);
    return t*t*t*(10.f+t*(6.f*t-15.f));
}

// Криві авторських сцен scene.py та Cycle/cycle.py в одиницях скелета.
inline float distanceAt(float key, bool draw, bool two) {
    const float full=two ? 83.5f : 70.5f;
    if (draw) {
        const float u=std::clamp((key-32.f)/15.f,0.f,1.f);
        return 2.4f*u*u*(3.f-2.f*u)+4.1f*ease(key,47,62)+12.f*ease(key,65,92)
               +(full-18.5f)*ease(key,105,150);
    }
    const float t=key-(two ? 96.f : 86.f);
    if (t<=0) return full;
    if (t>=92) return 0;
    struct Knot { float time, pos, rate; };
    const Knot points[]={{0,full,0},{13,.928f*full,-.011f*full},{46,.307f*full,-.020f*full},
                         {69,3.65f,-.20f},{80,2.15f,-.114f},{92,0,0}};
    for (int i=1;i<std::size(points);++i) {
        auto a=points[i-1],b=points[i];
        if (t>b.time) continue;
        const float dt=b.time-a.time,u=(t-a.time)/dt;
        return a.pos+(b.pos-a.pos)*u*u*(3-2*u)+dt*u*(1-u)*(a.rate*(1-u)-b.rate*u);
    }
    return 0;
}

// У Hip Cycle і W3 Arc форма дуги спільна, а час і відстань задає кожен кліп.
inline Guide railAt(float d, bool two, bool fitted, float weight) {
    const float radius=two ? 311.f : 315.f;
    // В оригінальному HKX останні одиниці шляху сповільнені.
    // Центр руків'я точно повторює кисть, кут залежить від фактичної глибини.
    const float u=ease(d,2.4f,13.f);
    const float turn=u*d/radius;
    const float c=std::cos(turn),s=std::sin(turn);
    // Зберігаємо шлях центра руків'я. Коротша сітка E потребує більшого
    // повороту. Коли її кінчик уже вийшов, повертаємо кут авторського HKX.
    const float fit=fitted ? ease(d,two ? 83.5f : 70.5f,two ? 74.f : 56.f) : 0.f;
    const float depth=d*(1-u*(1-u));
    const float angle=std::lerp(depth/radius,depth/(two ? 276.f : 242.f),fit);
    Guide result{};
    result.weight=weight;
    result.slide.position[0]=radius*(1-c)+16*s;
    result.slide.position[1]=std::lerp(-d,16*(1-c)-radius*s,u);
    result.slide.rotation[2]=std::sin(.5f*angle);
    result.slide.rotation[3]=std::cos(.5f*angle);
    return result;
}

inline Guide guideAt(float key, bool draw, bool two, bool fitted) {
    if (!std::isfinite(key) || key<0) return {};
    const float align=two ? 96.f : 86.f;
    const float weight=draw ? ease(key,163,150) : ease(key,align-13,align);
    if (weight<=0) return {};
    return railAt(distanceAt(key,draw,two),two,fitted,weight);
}

inline Guide guideFor(Item item, Pose motion, Pose pose, Attachment attachment,
                      float key, bool inHand, bool fitted) {
    if (!member(item) || (motion!=Pose::drawing && motion!=Pose::lowering)) return {};
    const bool draw=motion==Pose::drawing;
    if (inHand) {
        if (attachment!=Attachment::hand || (!draw && pose==Pose::up)) return {};
        // Якщо Skyrim не прийняв вкладання, не ховаємо клинок до кінця
        // таймауту тільки тому, що останній вимір уже пройшов контакт.
        if (!draw && key>(item==Item::two ? 188.f : 178.f)) return {};
    } else if (!draw || attachment!=Attachment::belt) return {};
    return guideAt(key,draw,item==Item::two,fitted);
}

// Після виходу кінчика зводимо положення моделі до живої кисті.
// Інтерполюємо поворот через відносний одиничний кватерніон без зміни масштабу.
inline bool blendToHand(Guide& guide, const float (&hand)[3][3], const float (&pos)[3]) {
    if (!(guide.weight>0)) return false;
    if (guide.weight>=1) return true;
    float base[3][3], relative[3][3]{};
    guide.slide.matrix(base);
    for (int i=0;i<3;++i) for (int j=0;j<3;++j) for (int k=0;k<3;++k)
        relative[i][j]+=hand[i][k]*base[j][k];
    const float trace=relative[0][0]+relative[1][1]+relative[2][2];
    if (!std::isfinite(trace) || trace<-.85f) return false;
    const float w=.5f*std::sqrt(1+trace);
    const float scale=(1-guide.weight)/(4*w);
    const float x=scale*(relative[2][1]-relative[1][2]);
    const float y=scale*(relative[0][2]-relative[2][0]);
    const float z=scale*(relative[1][0]-relative[0][1]);
    const float real=std::lerp(w,1.f,guide.weight);
    auto& q=guide.slide.rotation;
    const float a=q[2],b=q[3];
    q[0]=x*b+y*a;
    q[1]=y*b-x*a;
    q[2]=z*b+real*a;
    q[3]=real*b-z*a;
    for(int i=0;i<3;++i) {
        if (!std::isfinite(pos[i])) return false;
        guide.slide.position[i]=std::lerp(pos[i],guide.slide.position[i],guide.weight);
    }
    return true;
}
}
