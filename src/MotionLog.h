#pragma once
#include "Controller.h"
#include <array>
#include <format>
#include <optional>
#include <string>

namespace daisho {
// Єдиний знімок стану персонажа для поточного кадру, без перехоплення клавіш.
struct MovementSample {
    bool moving{}, backwards{}, sneaking{}, sprinting{};
};

// Короткі зміни всередині кліпу мають бути помітні й тоді, коли кінцева
// поза збігається з початковою. Форматуємо дані тільки при завершенні.
struct PostureLog {
    struct Flag {
        bool first{}, last{};
        std::array<std::int64_t,8> times{};
        std::size_t changes{};

        void observe(bool initial, bool value, std::int64_t ms) {
            if (initial) first=last=value;
            if (value==last) return;
            if (changes<times.size()) times[changes]=ms;
            ++changes;
            last=value;
        }
        std::string timeline() const {
            if (!changes) return "-";
            std::string result;
            bool on=first;
            for (std::size_t i=0; i<changes && i<times.size(); ++i) {
                if (i) result+=',';
                on=!on;
                result+=on ? '+' : '-';
                result+=std::to_string(times[i]);
            }
            if (changes>times.size()) result+=",...";
            return result;
        }
    };
    bool started{};
    Flag sneak, sprint;
    void observe(const MovementSample& m, std::int64_t ms) {
        sneak.observe(!started,m.sneaking,ms);
        sprint.observe(!started,m.sprinting,ms);
        started=true;
    }
    std::string summary() const {
        return std::format("sneakStart={} sneakEnd={} sneakChanges={} sneakAtMs={} "
                           "sprintStart={} sprintEnd={} sprintChanges={} sprintAtMs={}",
                           sneak.first,sneak.last,sneak.changes,sneak.timeline(),
                           sprint.first,sprint.last,sprint.changes,sprint.timeline());
    }
};

// Окремо від вузлів 3D, які можуть бути замінені саме на останньому кадрі.
class MotionLog {
    Item item=Item::none;
    Pose motion=Pose::down;
    CarryStyle style=CarryStyle::hip;
    std::int64_t start{}, event=-1, firstMove=-1, firstBack=-1;
    bool movingClip{}, switching{};
    PostureLog posture;

    void sample(const MovementSample& m, std::int64_t elapsed) {
        if (m.moving && firstMove<0) firstMove=elapsed;
        if (m.backwards && firstBack<0) firstBack=elapsed;
        posture.observe(m,elapsed);
    }
public:
    std::optional<std::string> observe(Item right, Pose pose, std::int64_t now, const MovementSample& m,
                                       CarryStyle carry, bool flow, bool changing, bool draw, bool sheathe) {
        std::optional<std::string> line;
        if (member(item)) {
            if (right==item && carry==style && now>=start) {
                const auto ms=now-start;
                const bool drawing=motion==Pose::drawing;
                if ((drawing ? draw : sheathe) && event<0) event=ms;
                sample(m,ms);
                if (pose==motion) return {};
                static constexpr const char* poses[]={"down","drawing","up","lowering"};
                const bool ok=pose==(drawing ? Pose::up : Pose::down);
                line=std::format("{} {} {} {} backwards={} ms={} eventMs={} result={} firstMoveMs={} firstBackMs={} endPose={} switch={} {}",
                    style==CarryStyle::rearBelt ? "W3" : style==CarryStyle::back ? "R2" : "Hip",
                    style==CarryStyle::back ? (drawing ? "Catch" : "Pauldron") : movingClip ? "Flow" : "Glide",
                    right==Item::one ? "1H" : "2H",drawing ? "draw" : "sheathe",firstBack>=0,
                    ms,event,ok ? "confirmed" : "interrupted",firstMove,firstBack,
                    poses[static_cast<int>(pose)],switching,posture.summary());
            }
            *this={};
        }
        if (member(right) && (pose==Pose::drawing || pose==Pose::lowering)) {
            item=right;
            motion=pose;
            style=carry;
            start=now;
            movingClip=flow;
            switching=changing;
            sample(m,0);
        }
        return line;
    }
};
}
