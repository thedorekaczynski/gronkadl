#include "game/rig_plans.h"
#include <cctype>

namespace gk::game::rig {
namespace {

const Plan kPlans[] = {
    // Baba rides a walking bench. The bench is the model's first skeleton
    // (pelvis, legs: the generic rule's hero), and Baba herself is baba_pelvis
    // .. baba_head on top of it, through bench_yaw -> bench_pitch. Both are
    // the hero; her pigeon (pidge_*) stays out.
    {"models/heroes_wip/baba/baba.vmdl", "baba", "Baba sits on a walking bench: both are the hero"},
};

bool same_path(const char* a, const char* b) {
    for (;; ++a, ++b) {
        const char x = *a == '\\' ? '/' : (char)tolower((unsigned char)*a);
        const char y = *b == '\\' ? '/' : (char)tolower((unsigned char)*b);
        if (x != y) return false;
        if (!x) return true;
    }
}

} // namespace

const Plan* plan_for(const char* model) {
    if (!model) return nullptr;
    for (const Plan& p : kPlans)
        if (same_path(p.model, model)) return &p;
    return nullptr;
}

const Plan* plans(int* count) {
    *count = (int)(sizeof kPlans / sizeof kPlans[0]);
    return kPlans;
}

} // namespace gk::game::rig
