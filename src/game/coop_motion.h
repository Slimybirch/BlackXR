#pragma once
// blackquest: what a partner's copy sends 30 times a second, shown between: each packet's own stamp (Header::ms, its
// sender's clock) says when it was so, not when it happened to arrive. Played back a little behind the newest, by one
// packet and the link's jitter as measured, so there are two states to go between; one late or lost is run on from its
// last way for a moment, and what that got wrong is taken back over a few frames, never in one
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace coop::motion {

constexpr double kStep = 33;      // ms between a sender's states
constexpr double kAhead = 100;    // ms run on past the newest at most, then it stands
constexpr double kSettle = 60;    // ms: a wrong guess is taken back at this rate
constexpr float kJump = 5;        // m between two states: put there, not moved

// a sender's clock seen from here
class Clock {
public:
    // a packet stamped `sent` taken at `now` (ms, this copy's)
    void Heard(uint32_t sent, double now) {
        if (!n_) at_ = 0, last_ = sent;
        at_ += double(int32_t(sent - last_));
        last_ = sent;
        double off = now - at_;
        if (n_ && std::fabs(off - low_) > 2000) n_ = 0, lag_ok_ = false;  // its clock jumped (or it slept)
        off_[n_++ % off_.size()] = off;
        const size_t have = std::min<size_t>(n_, off_.size());
        std::array<double, kKept> o = off_;
        std::sort(o.begin(), o.begin() + ptrdiff_t(have));
        low_ = o[0];
        // all but the latest few in a hundred: waiting for those too would hold everything back
        spread_ = std::min(o[(have - 1) * 95 / 100] - low_, 120.0);
    }
    // each frame: the lag eased to what the link needs now (time runs a little slow or fast, it never steps)
    void Frame(double now) {
        if (!n_) return;
        const double want = low_ + kStep + spread_ + 2, dt = std::clamp(now - frame_, 0.0, 100.0);
        frame_ = now;
        if (!lag_ok_ || std::fabs(want - lag_) > 400) lag_ = want, lag_ok_ = true;
        else lag_ += std::clamp(want - lag_, -0.05 * dt, 0.15 * dt);
    }
    bool On() const { return n_ && lag_ok_; }
    double Stamp(uint32_t sent) const { return at_ + double(int32_t(sent - last_)); }  // a stamp on Shown's scale
    double Shown() const { return frame_ - lag_; }  // the sender's time shown this frame
    double Now() const { return frame_ - low_; }    // and its time as its packets now arriving have it
    double Behind() const { return lag_ - low_; }
    double Spread() const { return spread_; }

private:
    static constexpr size_t kKept = 90;  // three seconds
    std::array<double, kKept> off_{};
    size_t n_ = 0;
    uint32_t last_ = 0;
    double at_ = 0, low_ = 0, spread_ = 0, lag_ = 0, frame_ = 0;
    bool lag_ok_ = false;
};

// N numbers over the sender's time; the first three a place in metres
template <int N>
class Track {
public:
    using Values = std::array<float, N>;
    void Clear() { n_ = 0, err_ = {}, shown_ = 0; }
    bool Any() const { return n_ > 0; }

    void Add(double t, const Values& v) {
        if (n_ && t < at(n_ - 1).t - 1000) Clear();  // (its clock started again)
        size_t i = n_;
        while (i > 0 && at(i - 1).t > t) i--;
        if (i > 0 && at(i - 1).t == t) return;
        if (i == 0 && n_ == kKept) return;
        // shown past the newest: the guess as it stood, so the new state's correction can be eased
        const bool guessed = n_ && shown_ > at(n_ - 1).t;
        const Values before = guessed ? Raw(shown_) : Values{};
        const float jump = n_ ? Distance(at(n_ - 1).v, v) : 0;
        if (jump > kJump && i == n_) Clear(), i = 0;
        if (n_ == kKept) {
            for (size_t k = 1; k < n_; k++) s_[k - 1] = s_[k];
            n_--, i--;
        }
        for (size_t k = n_; k > i; k--) s_[k] = s_[k - 1];
        s_[i] = {t, v};
        n_++;
        if (!guessed || jump > kJump) return;
        const Values after = Raw(shown_);
        for (int k = 0; k < N; k++) err_[size_t(k)] += before[size_t(k)] - after[size_t(k)];
    }

    // as at t; asked once a frame with a time that goes on
    Values At(double t) {
        if (!n_) return {};
        const float keep = shown_ && t > shown_ ? float(std::exp(-(t - shown_) / kSettle)) : 1.0f;
        if (t > shown_) shown_ = t;
        Values v = Raw(t);
        for (int k = 0; k < N; k++) err_[size_t(k)] *= keep, v[size_t(k)] += err_[size_t(k)];
        return v;
    }

private:
    static constexpr size_t kKept = 12;
    struct Sample {
        double t = 0;
        Values v{};
    };
    Sample& at(size_t i) { return s_[i]; }
    static float Distance(const Values& a, const Values& b) {
        return std::sqrt((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]));
    }
    Values Raw(double t) {
        if (n_ == 1 || t <= s_[0].t) return s_[0].v;
        size_t i = n_ - 1;
        while (i > 1 && s_[i - 1].t > t) i--;
        const Sample &a = s_[i - 1], &b = s_[i];
        const double span = std::max(b.t - a.t, 1.0);
        // (two states long apart say little of the way now: no running on from them)
        const double ahead = span > 200 ? 0 : kAhead;
        const float f = float((std::min(t, b.t + ahead) - a.t) / span);
        Values v;
        for (size_t k = 0; k < size_t(N); k++) v[k] = a.v[k] + (b.v[k] - a.v[k]) * f;
        return v;
    }
    std::array<Sample, kKept> s_{};
    size_t n_ = 0;
    double shown_ = 0;
    Values err_{};
};

// a direction between two: its length back
inline void Unit(float* v) {
    const float l = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    if (l > 1e-4f) v[0] /= l, v[1] /= l, v[2] /= l;
}
// degrees a, by whole turns to within half a one of b
inline float Near(float a, float b) { return a - 360.0f * std::round((a - b) / 360.0f); }

}  // namespace coop::motion
