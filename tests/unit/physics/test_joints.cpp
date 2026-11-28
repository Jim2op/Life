#include <doctest/doctest.h>
#include <kiln/physics/world.h>

#include <cmath>
#include <vector>

using namespace kiln;
using namespace kiln::math;
using namespace kiln::physics;

namespace {

BodyId anchor(PhysicsWorld& w, Vec3 p) {
  BodyDesc d;
  d.motion = MotionType::Static;
  d.shape.type = ShapeType::Sphere;
  d.shape.radius = 0.05f;
  d.position = p;
  d.layer = 5;
  d.mask = 0;  // collides with nothing
  return w.create_body(d);
}

BodyDesc capsule_desc(Vec3 p, float hh, float r, float mass, Quat q = Quat::identity()) {
  BodyDesc d;
  d.shape.type = ShapeType::Capsule;
  d.shape.half_height = hh;
  d.shape.radius = r;
  d.position = p;
  d.rotation = q;
  d.mass = mass;
  d.allow_sleep = false;
  return d;
}

const Quat kXtoY = Quat::from_axis_angle(Vec3::unit_z(), kHalfPi);  // frame whose X axis is world +Y

}  // namespace

TEST_CASE("joint: ball pendulum keeps its length and doesn't gain energy") {
  PhysicsWorld w;
  const BodyId a = anchor(w, {0, 3, 0});
  BodyDesc bob;
  bob.shape.type = ShapeType::Sphere;
  bob.shape.radius = 0.1f;
  bob.position = {1, 3, 0};  // horizontal start
  bob.allow_sleep = false;
  bob.angular_damping = 0;
  const BodyId b = w.create_body(bob);
  JointDesc j;
  j.type = JointType::Ball;
  j.a = a;
  j.b = b;
  j.frame_b.position = {-1, 0, 0};
  const JointId id = w.create_joint(j);
  float max_sep = 0, max_y = -1e9f;
  for (int i = 0; i < 600; ++i) {
    w.step(1.0f / 60.0f);
    max_sep = max(max_sep, w.joint_separation(id));
    if (i > 30) max_y = max(max_y, w.pose(b).position.y);
  }
  MESSAGE("pendulum: max anchor separation " << max_sep * 1000 << " mm, highest return " << max_y << " (start 3)");
  CHECK(max_sep < 0.005f);
  CHECK(max_y <= 3.0f + 1e-3f);  // never swings higher than it started
  CHECK(max_y > 2.8f);           // and doesn't lose much either
}

TEST_CASE("joint: a hanging chain of 10 capsules stays connected and settles") {
  PhysicsWorld w;
  const BodyId top = anchor(w, {0, 6, 0});
  BodyId prev = top;
  std::vector<JointId> joints;
  std::vector<BodyId> links;
  for (int i = 0; i < 10; ++i) {
    // Links start horizontal (pointing +X) so the chain swings down.
    BodyDesc ld = capsule_desc({0.25f + 0.5f * float(i), 6, 0}, 0.15f, 0.05f, 1.0f, Quat::from_axis_angle(Vec3::unit_z(), kHalfPi));
    ld.linear_damping = 1.0f;  // air drag, so the swing dies out within the test
    ld.angular_damping = 1.0f;
    const BodyId link = w.create_body(ld);
    JointDesc j;
    j.type = JointType::Ball;
    j.a = prev;
    j.b = link;
    j.frame_a.position = i == 0 ? Vec3{0, 0, 0} : Vec3{0, -0.25f, 0};  // previous link's far end (local -Y)
    j.frame_b.position = {0, 0.25f, 0};                                 // this link's near end (local +Y)
    joints.push_back(w.create_joint(j));
    links.push_back(link);
    prev = link;
  }
  float max_sep = 0;
  for (int i = 0; i < 600; ++i) {
    w.step(1.0f / 60.0f);
    for (JointId id : joints) max_sep = max(max_sep, w.joint_separation(id));
  }
  const Vec3 end = w.pose(links.back()).position;
  MESSAGE("chain: max separation " << max_sep * 1000 << " mm, end at (" << end.x << ", " << end.y << ")");
  CHECK(max_sep < 0.01f);
  CHECK(end.y < 6.0f - 4.0f);           // hanging down
  CHECK(std::fabs(end.x) < 0.5f);
}

TEST_CASE("joint: hinge only turns about its axis and respects its limits") {
  PhysicsWorld w;
  w.settings().gravity = {0, 0, 0};
  const BodyId post = anchor(w, {0, 0, 0});
  BodyDesc door;
  door.shape.type = ShapeType::Box;
  door.shape.half_extents = {0.5f, 1.0f, 0.05f};
  door.position = {0.5f, 1, 0};
  door.angular_velocity = {3, 2, 0};  // spin about Y (allowed) and X (forbidden)
  door.allow_sleep = false;
  const BodyId b = w.create_body(door);
  JointDesc j;
  j.type = JointType::Hinge;
  j.a = post;
  j.b = b;
  j.frame_a = {{0, 1, 0}, kXtoY};
  j.frame_b = {{-0.5f, 0, 0}, kXtoY};
  j.twist_min = radians(-45.0f);
  j.twist_max = radians(45.0f);
  const JointId id = w.create_joint(j);
  float worst_tilt = 0, worst_angle = 0;
  for (int i = 0; i < 300; ++i) {
    w.step(1.0f / 60.0f);
    const Vec3 up = rotate(w.pose(b).rotation, Vec3::unit_y());
    worst_tilt = max(worst_tilt, std::acos(clamp(up.y, -1.0f, 1.0f)));
    const Quat rel = w.joint_relative_rotation(id);
    worst_angle = max(worst_angle, std::fabs(2.0f * std::atan2(rel.x, rel.w)));
  }
  MESSAGE("hinge: max tilt off axis " << degrees(worst_tilt) << " deg, max hinge angle " << degrees(worst_angle) << " deg");
  CHECK(worst_tilt < radians(1.0f));
  CHECK(worst_angle < radians(47.0f));
}

TEST_CASE("joint: swing-twist cone limit holds an arm under gravity") {
  PhysicsWorld w;
  const BodyId shoulder = anchor(w, {0, 2, 0});
  // Upper arm pointing +X (twist axis), hanging under gravity would swing down 90 degrees.
  const BodyId arm = w.create_body(capsule_desc({0.15f, 2, 0}, 0.1f, 0.04f, 2.0f, Quat::from_axis_angle(Vec3::unit_z(), -kHalfPi)));
  JointDesc j;
  j.type = JointType::SwingTwist;
  j.a = shoulder;
  j.b = arm;
  j.frame_a = {{0, 0, 0}, Quat::identity()};
  j.frame_b = {{0, 0.15f, 0}, Quat::from_axis_angle(Vec3::unit_z(), kHalfPi)};  // arm's local +Y maps to frame X
  j.swing_limit = radians(30.0f);
  j.twist_min = radians(-20.0f);
  j.twist_max = radians(20.0f);
  const JointId id = w.create_joint(j);
  float worst = 0;
  for (int i = 0; i < 300; ++i) {
    w.step(1.0f / 60.0f);
    const Vec3 t = rotate(w.joint_relative_rotation(id), Vec3::unit_x());
    worst = max(worst, std::acos(clamp(t.x, -1.0f, 1.0f)));
  }
  MESSAGE("swing-twist: max swing " << degrees(worst) << " deg (limit 30)");
  CHECK(worst < radians(32.0f));
  CHECK(worst > radians(25.0f));  // gravity really pushed it to the limit
}

TEST_CASE("joint: fixed joint welds two bodies") {
  PhysicsWorld w;
  BodyDesc g;
  g.motion = MotionType::Static;
  g.shape.type = ShapeType::Box;
  g.shape.half_extents = {10, 0.5f, 10};
  g.position = {0, -0.5f, 0};
  w.create_body(g);
  BodyDesc box;
  box.shape.type = ShapeType::Box;
  box.shape.half_extents = {0.3f, 0.3f, 0.3f};
  box.position = {0, 2, 0};
  const BodyId a = w.create_body(box);
  box.position = {0.6f, 2.3f, 0};
  box.angular_velocity = {0, 0, 4};
  const BodyId b = w.create_body(box);
  JointDesc j;
  j.type = JointType::Fixed;
  j.a = a;
  j.b = b;
  j.frame_a.position = {0.3f, 0.15f, 0};
  j.frame_b.position = {-0.3f, -0.15f, 0};
  const JointId id = w.create_joint(j);
  float worst_angle = 0, worst_sep = 0;
  for (int i = 0; i < 300; ++i) {
    w.step(1.0f / 60.0f);
    worst_angle = max(worst_angle, angle_between(w.joint_relative_rotation(id), Quat::identity()));
    worst_sep = max(worst_sep, w.joint_separation(id));
  }
  MESSAGE("fixed: max relative angle " << degrees(worst_angle) << " deg, max separation " << worst_sep * 1000 << " mm");
  CHECK(worst_angle < radians(2.0f));
  CHECK(worst_sep < 0.01f);
}

TEST_CASE("joint: velocity motor spins a wheel up to its target") {
  PhysicsWorld w;
  w.settings().gravity = {0, 0, 0};
  const BodyId axle = anchor(w, {0, 0, 0});
  BodyDesc wheel;
  wheel.shape.type = ShapeType::Sphere;
  wheel.shape.radius = 0.3f;
  wheel.allow_sleep = false;
  const BodyId b = w.create_body(wheel);
  JointDesc j;
  j.type = JointType::Hinge;
  j.a = axle;
  j.b = b;
  j.motor = MotorMode::Velocity;
  j.motor_velocity = {5, 0, 0};  // 5 rad/s about the hinge (X) axis
  j.motor_max_torque = 10.0f;
  w.create_joint(j);
  for (int i = 0; i < 120; ++i) w.step(1.0f / 60.0f);
  CHECK(w.angular_velocity(b).x == doctest::Approx(5.0f).epsilon(0.02));
}

TEST_CASE("joint: pose motor holds an arm against gravity; a weak motor can't") {
  for (float torque : {60.0f, 1.0f}) {
    PhysicsWorld w;
    const BodyId shoulder = anchor(w, {0, 2, 0});
    const BodyId arm = w.create_body(capsule_desc({0.25f, 2, 0}, 0.2f, 0.05f, 3.0f, Quat::from_axis_angle(Vec3::unit_z(), -kHalfPi)));
    JointDesc j;
    j.type = JointType::Ball;
    j.a = shoulder;
    j.b = arm;
    j.frame_b = {{0, 0.25f, 0}, Quat::from_axis_angle(Vec3::unit_z(), kHalfPi)};
    j.motor = MotorMode::Pose;
    j.motor_target = Quat::identity();  // keep the arm straight out along +X
    j.motor_max_torque = torque;
    const JointId id = w.create_joint(j);
    for (int i = 0; i < 180; ++i) w.step(1.0f / 60.0f);
    const float err = angle_between(w.joint_relative_rotation(id), Quat::identity());
    MESSAGE("pose motor " << torque << " N*m: error " << degrees(err) << " deg");
    if (torque > 10) CHECK(err < radians(3.0f));   // 3 kg * 9.81 * 0.25 m ~ 7.4 N*m needed
    else CHECK(err > radians(45.0f));               // too weak: the arm droops
  }
}

TEST_CASE("joint: connected bodies don't collide unless asked") {
  for (bool collide : {false, true}) {
    PhysicsWorld w;
    w.settings().gravity = {0, 0, 0};
    BodyDesc d;
    d.shape.type = ShapeType::Sphere;
    d.shape.radius = 0.5f;
    d.allow_sleep = false;
    const BodyId a = w.create_body(d);
    d.position = {0.6f, 0, 0};  // overlapping
    const BodyId b = w.create_body(d);
    JointDesc j;
    j.type = JointType::Ball;
    j.a = a;
    j.b = b;
    j.frame_a.position = {0.3f, 0, 0};
    j.frame_b.position = {-0.3f, 0, 0};
    j.collide_connected = collide;
    w.create_joint(j);
    w.step(1.0f / 60.0f);
    CHECK((w.stats().contacts > 0) == collide);
  }
}
