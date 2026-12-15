#pragma once
#include "Glide.h"

namespace daisho::glide {
#include "GlideSupport.inl"
static_assert([] {
    if (std::size(supportPoses)!=std::size(tracks)) return false;
    for (int i=0;i<std::size(tracks);++i)
        if (supportPoses[i].size()!=tracks[i].clip.keys.size()) return false;
    return true;
}());

struct SupportPose {
    float palm[3];
    float chest[3][3];
};

inline float ramp(float value, float a, float b) {
    const float w=std::clamp((value-a)/(b-a),0.f,1.f);
    return w*w*(3.f-2.f*w);
}

// Номери ключів у Hip Cycle, від нуля для кожного HKX.
inline float supportWeight(int n, float k) {
    if (!(n&1)) return ramp(k,9,31)*ramp(k,(n&2)?186:201,151);
    const float seat=float(tracks[n].clip.contact);
    return ramp(k,(n&2)?32:10,(n&2)?64:48)*ramp(k,seat+releaseKeys,seat);
}

// Поправка в просторі кріплення (Pelvis або Spine1). Обертання задає
// корпус, долоня задає місце контакту незалежно від повороту пальців.
inline rear::Mount supportAt(std::span<const rear::Mount> poses, float k, const SupportPose& live,
                             float& distance, float weight) {
    distance=0;
    if (!std::isfinite(k) || k<0 || poses.size()<2 || k>=float(poses.size()-1) || !(weight>0)) return {};
    const int i=int(k);
    const auto& a=poses[i];
    const auto& b=poses[i+1];
    rear::Mount ref;
    for (int j=0;j<3;++j)
        ref.position[j]=std::lerp(a.position[j],b.position[j],k-i);
    for (int j=0;j<4;++j)
        ref.rotation[j]=std::lerp(a.rotation[j],b.rotation[j],k-i);
    float source[3][3],delta[3][3]{};
    ref.matrix(source);
    for(int r=0;r<3;++r) {
        const float d=live.palm[r]-ref.position[r];
        distance+=d*d;
        for(int c=0;c<3;++c) for(int j=0;j<3;++j)
            delta[r][c]+=live.chest[r][j]*source[c][j];
    }
    distance=std::sqrt(distance);
    const float trace=delta[0][0]+delta[1][1]+delta[2][2];
    if (!std::isfinite(trace) || !std::isfinite(distance)) { distance=0; return {}; }
    // Відсіюємо зламану матрицю або позу стороннього кліпу.
    const float mix=weight*ramp(trace,.5f,1.65f)*ramp(distance,68.f,52.f);
    if (mix<=0.f) return {};
    const float w=.5f*std::sqrt(1.f+trace);
    const float s=mix/(4.f*w);
    rear::Mount correction;
    correction.rotation[0]=s*(delta[2][1]-delta[1][2]);
    correction.rotation[1]=s*(delta[0][2]-delta[2][0]);
    correction.rotation[2]=s*(delta[1][0]-delta[0][1]);
    correction.rotation[3]=std::lerp(1.f,w,mix);
    float rotate[3][3];
    correction.matrix(rotate);
    for(int r=0;r<3;++r) {
        correction.position[r]=std::lerp(ref.position[r],live.palm[r],mix);
        for(int j=0;j<3;++j) correction.position[r]-=rotate[r][j]*ref.position[j];
    }
    return correction;
}

inline rear::Mount support(int n, float k, const SupportPose& live, float& distance) {
    if (n<0 || n>=std::size(supportPoses)) { distance=0; return {}; }
    return supportAt(supportPoses[n],k,live,distance,supportWeight(n,k));
}
}
