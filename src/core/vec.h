// Small vector maths for the room. No platform, no GPU.
#pragma once
#include <cmath>

namespace fi {

struct Vec3 {
  float x = 0, y = 0, z = 0;
};
inline Vec3 operator+(Vec3 a, Vec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline Vec3 operator-(Vec3 a, Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline Vec3 operator*(Vec3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
inline float dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline float length(Vec3 a) { return std::sqrt(dot(a, a)); }
inline Vec3 normalize(Vec3 a) {
  float l = length(a);
  return l > 0 ? a * (1.0f / l) : a;
}

struct Ray {
  Vec3 origin;
  Vec3 dir;  // normalised
};

constexpr float kPi = 3.14159265358979f;

struct Quat {
  float x = 0, y = 0, z = 0, w = 1;
};
inline Vec3 rotate(Quat q, Vec3 v) {  // q v q*
  Vec3 u{q.x, q.y, q.z};
  Vec3 t{2 * (u.y * v.z - u.z * v.y), 2 * (u.z * v.x - u.x * v.z), 2 * (u.x * v.y - u.y * v.x)};
  Vec3 c{u.y * t.z - u.z * t.y, u.z * t.x - u.x * t.z, u.x * t.y - u.y * t.x};
  return v + t * q.w + c;
}
inline Quat quat_axis_angle(Vec3 axis, float angle) {
  Vec3 a = normalize(axis) * std::sin(angle / 2);
  return {a.x, a.y, a.z, std::cos(angle / 2)};
}

struct Pose {
  Quat orientation;
  Vec3 position;
};

inline Quat operator*(Quat a, Quat b) {  // b first, then a
  return {a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y, a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
          a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w, a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z};
}
inline Quat conjugate(Quat q) { return {-q.x, -q.y, -q.z, q.w}; }

// Where your play space stands in the room: walking moves it, turning turns it. The headset tracks you inside
// it (its LOCAL space); the room's panels and walls are in the room's space.
struct Rig {
  Vec3 pos;        // on the floor's plane (y stays 0)
  float yaw = 0;   // radians, positive turns right, as everywhere
  Quat turn() const { return quat_axis_angle({0, 1, 0}, -yaw); }
  Pose to_room(const Pose& local) const { return {turn() * local.orientation, pos + rotate(turn(), local.position)}; }
  Pose to_local(const Pose& room) const {
    Quat back = conjugate(turn());
    return {back * room.orientation, rotate(back, room.position - pos)};
  }
};

}  // namespace fi
