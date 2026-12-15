#pragma once
#include "Controller.h"

namespace daisho {
template<class Child, class Root>
bool attachedTo(const Child* child, const Root* root) {
    for (auto* p = child; p; p = p->parent)
        if (p == root) return true;
    return false;
}

// Деякі камери залишають тіло в кадрі, але перемикають руки окремо.
// Перевіряємо лише скелет першої особи, не змінюючи його вузли.
template<class Object, class Ref>
bool hasFirstPersonHand(Object* first, Object* world, Ref& arm) {
    if (!first || first == world) {
        arm.reset();
        return false;
    }
    if (!attachedTo(arm.get(), first))
        arm.reset(first->GetObjectByName("NPC R UpperArm [RUar]"));

    // Improved Camera з руками третьої особи зменшує плече 1P до 0.001.
    // Повторно читаємо видимість щокадру, навіть якщо скелет не змінився.
    for (auto* p = arm.get(); p; p = p->parent) {
        if (p->GetAppCulled() || !(p->local.scale > 0.01f)) return false;
        if (p == first) return true;
    }
    return false;
}

// Порожні піхви визначає момент захвату, незалежно від камери.
template<class Node>
void showPair(const Visibility& view, bool firstPersonHand, const Node (&stored)[2], const Node (&carried)[2],
              bool guided=false) {
    for (int i = 0; i < 2; ++i) {
        const bool inHand = view.inHand == (i ? Item::two : Item::one);
        // До повного виходу показуємо одну рухому копію в групі піхов.
        // Власні руки 1P приховують обидві копії активного предмета.
        stored[i]->SetAppCulled(inHand && (!guided || firstPersonHand));
        carried[i]->SetAppCulled(!inHand || firstPersonHand || guided);
    }
}
}
