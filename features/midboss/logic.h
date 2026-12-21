// features/midboss/logic.h - whether the enemy team is taking the Mid-Boss,
// from what the client has of it each tick. Pure: no game memory, no
// settings.
//
// The client isn't told who hits the boss, so the call is made from where
// heroes stand: its health falling while neither you nor a teammate is near
// it means the enemy team is on it. Health read while it is out of the
// network's view is as last seen, so those ticks decide nothing.
//
// Two alerts per attempt: when it starts, and when its health comes within
// kWarnAbove of the fraction where it roars (game/midboss.h) for the enemy
// team. An attempt ends when the boss heals back to full, goes kQuiet
// seconds without losing health, dies or is replaced.
#pragma once
#include <cstdint>

namespace gk::midboss {

constexpr float kNear = 1600;       // units: a hero this close may be the one hitting it
constexpr double kWindow = 3;       // seconds a loss is measured over
constexpr float kLoss = 0.01f;      // of max health lost within kWindow: someone is hitting it
constexpr double kQuiet = 15;       // seconds without loss: the attempt is over
constexpr float kWarnAbove = 0.1f;  // of max health above the roar: the second alert

struct Look {
    double time = 0;
    bool found = false;        // a Mid-Boss in the world
    uint32_t handle = 0;
    bool alive = false;
    bool dormant = false;      // out of the network's view: health as last seen
    int health = 0, max_health = 0;
    bool roared = false;       // m_bHasPlayedLowHealthSound
    bool ally_near = false;    // you or a living teammate within kNear
    bool enemy_near = false;   // a living, networked enemy hero within kNear
};

enum class Say : uint8_t { None, Started, NearRoar };

enum class Who : uint8_t { Nobody, Enemy, Yours };

class Watch {
public:
    // One tick. `roar_at` is the fraction it roars under when the enemy
    // team hits it, negative when unknown.
    Say step(const Look& l, float roar_at);

    Who who() const { return who_; }
    // Of max health lost over the last kWindow (0 when not measured).
    float loss() const { return loss_; }
    bool warned() const { return warned_; }

private:
    void reset();
    struct Sample {
        double time;
        int health;
    };
    static constexpr int kSamples = 64;
    Sample s_[kSamples]{};
    int n_ = 0, head_ = 0;
    uint32_t handle_ = 0;
    double last_loss_ = -1;    // time the health last fell
    float loss_ = 0;
    Who who_ = Who::Nobody;
    bool started_ = false, warned_ = false;
};

} // namespace gk::midboss
