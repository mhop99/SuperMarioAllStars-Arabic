// Level enemies the wide view has before the 256 px would (SMB1's engine,
// SMB2, SMB3; Super Mario World's own is SmwEngine::earlyLoad). The wider
// range spawns them up to a margin's width sooner, so by the time the player
// met them they had walked that much further: turned at a wall, off their
// ledge, past the player's jump (user's tester; a flight through every level,
// K:/smas_qa/beh/og.py: up to one walker in five at a run, three in four with
// stops, not where the console has it). So till the console's own spawn
// column reaches them they keep to their start, drawn and moving, and set off
// from there when they would on the console:
//  - on foot: stepping on the spot while the screen comes on; with time to
//    spare, or the screen still, to and fro by the start, not over an edge.
//    One that starts in the air falls as it would, and waits where it lands,
//    the time it fell longer: from there on it's where the console has it;
//  - in hops: held; with time to spare its hops its own, its X kept;
//  - others by kind: held (kPark), or as they are (kAsIs).
// The player beside one: off at once.
//
// The game's side is a view of one object (T), its variables by index: kVars
// of them, kX, kXHi, kXSub, kY, kYHi, kSpd among them. (keep: what of its
// start stands still for any kind held, a fuse say.)
#pragma once
#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <cstring>

class EarlyHold {
public:
  enum Kind : uint8_t { kAsIs, kWalk, kHop, kPark };
  static constexpr int kSlots = 9, kMaxVars = 16;
  struct Slot {
    int8_t side;     // 1: ahead, right; -1: left; 0: none
    uint8_t id;      // (the object it is, to know it's still that one)
    uint8_t caught;  // its start taken
    uint8_t landed;  // (on foot: on the ground; its start is where it got there)
    uint8_t wait;    // ... and the frames it took
    uint8_t settle;  // (in hops: one of its own on)
    uint8_t due;  // frames since the console's column reached it
    int16_t col;  // its column, in px
    uint8_t start[kMaxVars];
  };
  Slot slot[kSlots] = {};
  // The camera's speed, px in 16 frames, and its X in the last 16 (kept in
  // save states with the slots, so that play goes on the same from one).
  struct Camera {
    int16_t speed;
    int16_t x[16];
    uint8_t at, n;
  };
  Camera camera = {};

  void reset() {
    std::memset(slot, 0, sizeof(slot));
    camera = Camera{};
    at_ = -1;
  }
  void forget() {
    for (Slot& e : slot) e.side = 0;
  }
  // Each frame, with the camera's X.
  void frame(int cam) {
    Camera& c = camera;
    if (c.n && std::abs((int16_t)(cam - c.x[c.at & 15])) > 32) c.n = 0;  // (a jump: measured anew)
    c.at = (c.at + 1) & 15;
    if (c.n >= 16) c.speed = (int16_t)(cam - c.x[c.at]);
    else c.n++;
    c.x[c.at] = (int16_t)cam;
  }
  void take(int s, int side, uint8_t id, int col) {
    slot[s] = Slot{};
    slot[s].side = (int8_t)side;
    slot[s].id = id;
    slot[s].col = (int16_t)col;
  }

  // Before the object's update.
  template <class T>
  void before(T t, int s) {
    at_ = -1;
    Slot& e = slot[s];
    if (!e.side) return;
    if (t.id() != e.id || !t.alive()) {
      e.side = 0;
      return;
    }
    if (!t.ready()) return;  // (being set up)
    const int left = t.away(e.side, e.col);
    if (left <= 0 && !t.frozen() && e.due < 255) e.due++;
    const auto dir = [](uint8_t v) { return (int8_t)v > 0 ? 1 : (int8_t)v < 0 ? -1 : 0; };
    if (e.due > T::kDue + e.wait || t.playerNear()) {
      if (e.caught && t.kind() == kWalk && dir(t.var(T::kSpd)) * dir(e.start[T::kSpd]) < 0) t.turn();
      e.side = 0;
      return;
    }
    if (!e.caught) {
      e.caught = 1;
      for (int k = 0; k < T::kVars; k++) e.start[k] = t.var(k);
      if (t.kind() == kAsIs) {
        e.side = 0;
        return;
      }
    }
    for (int k = 0; k < T::kVars; k++) was_[k] = t.var(k);
    at_ = s;
  }

  // After it.
  template <class T>
  void after(T t, int s) {
    if (at_ != s) return;
    at_ = -1;
    Slot& e = slot[s];
    if (t.id() != e.id || !t.ready()) {  // (hit, gone)
      e.side = 0;
      return;
    }
    if (t.frozen()) return;
    t.keep(e.start);
    const auto put = [&](const uint8_t* from) {
      for (int k = 0; k < T::kVars; k++) t.var(k) = from[k];
    };
    const auto x16 = [](const uint8_t* v) { return (int16_t)(v[T::kX] | v[T::kXHi] << 8); };
    const auto keepX = [&](const uint8_t* from) {
      for (int k : {T::kX, T::kXHi, T::kXSub}) t.var(k) = from[k];
    };
    const int away = t.away(e.side, e.col), on = e.side > 0 ? camera.speed : -camera.speed;
    const int left = away <= 0 ? 0 : on > 0 ? away * 16 / on : 0x7fff;  // (frames till then)
    const Kind kind = t.kind();
    if (kind == kPark) {
      put(e.start);
    } else if (kind == kHop) {
      // (with the line near, a hop of its own ended first)
      const auto y16 = [](const uint8_t* v) { return (int16_t)(v[T::kY] | v[T::kYHi] << 8); };
      if (left >= kSoon && away > kNear) e.settle = 1;
      else if (e.settle && std::abs(y16(was_) - y16(e.start)) <= 3) e.settle = 0;
      if (e.settle) keepX(e.start);
      else put(e.start);
    } else if (kind == kWalk) {
      if (!e.landed) {
        if (e.wait < kFall) e.wait++;
        if (!t.grounded()) return;
        e.landed = 1;
        for (int k = 0; k < T::kVars; k++) e.start[k] = t.var(k);
        return;
      }
      if (!e.start[T::kSpd]) t.wayTo(e.start);  // (its way set as it first walks)
      const int x0 = x16(e.start), was = (int16_t)(x16(was_) - x0);
      const int now = (int16_t)((t.var(T::kX) | t.var(T::kXHi) << 8) - x0);
      if (left < kSoon || away <= kStep) {
        if (std::abs(was) <= 1 || (was < 0) != (now < 0)) {
          t.walkAs(e.start);  // (at its start, on the spot)
          keepX(e.start);
        } else if ((now > was) == (was > 0) && now != was) {
          t.turn();  // (home)
        }
      } else if (!t.grounded()) {
        put(was_);  // (an edge: not over it)
        t.turn();
      } else {
        const int beat = std::min(away / 4, kBeat), v = (int8_t)t.var(T::kSpd);
        if (now >= beat ? v > 0 : now <= -beat && v < 0) t.turn();
      }
    }
  }

private:
  static constexpr int kBeat = 24;    // (px to and fro)
  static constexpr int kSoon = 64;    // (frames to its time: back at its start by then)
  static constexpr int kStep = 12;    // (px to the line, the screen still: on the spot)
  static constexpr int kNear = 40;    // (... the hops of its own over)
  static constexpr int kFall = 120;   // (frames, the longest fall waited for)
  uint8_t was_[kMaxVars] = {};
  int at_ = -1;
};
