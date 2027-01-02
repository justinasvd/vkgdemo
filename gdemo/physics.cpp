// SPDX-FileCopyrightText: 2027 Justinas V. Daugmaudis
// SPDX-License-Identifier: BSL-1.0

module;

#include <Jolt/Jolt.h>

#include <Jolt/Core/Factory.h>
#include <Jolt/Core/JobSystemSingleThreaded.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Body/BodyFilter.h>
#include <Jolt/Physics/Character/CharacterVirtual.h>
#include <Jolt/Physics/Collision/BroadPhase/BroadPhaseLayerInterfaceTable.h>
#include <Jolt/Physics/Collision/BroadPhase/ObjectVsBroadPhaseLayerFilterTable.h>
#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/CollidePointResult.h>
#include <Jolt/Physics/Collision/CollideShape.h>
#include <Jolt/Physics/Collision/CollisionCollectorImpl.h>
#include <Jolt/Physics/Collision/ObjectLayerPairFilterTable.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/ConvexHullShape.h>
#include <Jolt/Physics/Collision/Shape/RotatedTranslatedShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/Collision/Shape/StaticCompoundShape.h>
#include <Jolt/Physics/Constraints/DistanceConstraint.h>
#include <Jolt/Physics/PhysicsSettings.h>
#include <Jolt/Physics/PhysicsSystem.h>
#include <Jolt/RegisterTypes.h>

#include <spdlog/spdlog.h>

// The package doesn't tell CMake its version
#if JPH_VERSION_MAJOR < 5 || (JPH_VERSION_MAJOR == 5 && JPH_VERSION_MINOR < 7)
#error "Jolt 5.7 or later is required"
#endif

module gdemo;

import std;
import glm;

namespace gdemo
{

// Jolt is tuned for meters, and the units of the level are centimeters
static constexpr float units_per_meter = 100.0f;

// How far the joints let the hanging models get apart, in units of the level. The level doesn't
// tell, but in a recording of the original there are gaps about this wide between the planks of the
// bridge.
static constexpr float rope_length = 3.0f;

// The hanging models are heavier than the level says. That pulls the ropes tight without changing
// how deep they sag. Otherwise a grown-up would bend the bridge so much that its ends get too steep
// to walk up.
static constexpr float mass_scale = 4.0f;

[[nodiscard]] static JPH::Vec3 to_jolt(const glm::vec3& v) noexcept
{
    return JPH::Vec3{v.x, v.y, v.z} / units_per_meter;
}

[[nodiscard]] static glm::vec3 from_jolt(JPH::Vec3Arg v) noexcept
{
    return glm::vec3{v.GetX(), v.GetY(), v.GetZ()} * units_per_meter;
}

[[nodiscard]] static JPH::Quat to_jolt(const glm::quat& q) noexcept
{
    return {q.x, q.y, q.z, q.w};
}

[[nodiscard]] static glm::quat from_jolt(JPH::QuatArg q) noexcept
{
    return {q.GetW(), q.GetX(), q.GetY(), q.GetZ()};
}

/// @brief The global state of Jolt.
class jolt_runtime
{
public:
    jolt_runtime()
    {
        // Otherwise RegisterTypes() aborts
        if (!JPH::VerifyJoltVersionID()) {
            throw std::runtime_error{"Jolt was built with other options than its headers expect"};
        }
        JPH::RegisterDefaultAllocator();
        JPH::Factory::sInstance = new JPH::Factory{};
        JPH::RegisterTypes();
    }

    ~jolt_runtime()
    {
        JPH::UnregisterTypes();
        delete std::exchange(JPH::Factory::sInstance, nullptr);
    }

    jolt_runtime(const jolt_runtime&) = delete;
    jolt_runtime& operator=(const jolt_runtime&) = delete;
};

/// @brief What collides with what.
struct collision_layers {
    static constexpr JPH::ObjectLayer world = 0;
    static constexpr JPH::ObjectLayer moving = 1;
    static constexpr JPH::ObjectLayer hanging = 2;
    static constexpr JPH::uint count = 3;

    collision_layers()
    {
        pairs.EnableCollision(world, moving);
        pairs.EnableCollision(moving, moving);
        // The joints hold the hanging models right next to each other and to the world, where
        // collisions would only get in the way
        pairs.EnableCollision(hanging, moving);
        broad_phase.MapObjectToBroadPhaseLayer(world, JPH::BroadPhaseLayer{world});
        broad_phase.MapObjectToBroadPhaseLayer(moving, JPH::BroadPhaseLayer{moving});
        broad_phase.MapObjectToBroadPhaseLayer(hanging, JPH::BroadPhaseLayer{hanging});
        // Copies what the others say, so they have to be complete by now
        object_vs_broad_phase.emplace(broad_phase, count, pairs, count);
    }

    JPH::ObjectLayerPairFilterTable pairs{count};
    JPH::BroadPhaseLayerInterfaceTable broad_phase{count, count};
    std::optional<JPH::ObjectVsBroadPhaseLayerFilterTable> object_vs_broad_phase;
};

/// @return Nothing if there isn't anything solid
[[nodiscard]] static JPH::ShapeRefC make_shape(std::span<const convex_solid> solids)
{
    JPH::StaticCompoundShapeSettings compound;
    compound.SetEmbedded();
    std::size_t skipped = 0;
    for (const convex_solid& solid : solids) {
        JPH::Array<JPH::Vec3> points;
        points.reserve(solid.size());
        for (const glm::vec3& corner : solid) {
            points.push_back(to_jolt(corner));
        }
        // Without a convex radius, so that the corners stay sharp
        JPH::ConvexHullShapeSettings hull{points, 0.0f};
        hull.SetEmbedded();
        if (const auto res = hull.Create(); res.IsValid()) {
            compound.AddShape(JPH::Vec3::sZero(), JPH::Quat::sIdentity(), res.Get());
        } else {
            ++skipped; // Thinner than Jolt can tell
        }
    }
    if (skipped != 0) {
        spdlog::debug("Physics: {} of {} solids are too thin", skipped, solids.size());
    }
    if (compound.mSubShapes.empty()) {
        return {};
    }
    const auto res = compound.Create();
    if (res.HasError()) {
        throw std::runtime_error{std::format("Could not build the collision shape: {}",
                                             std::string_view{res.GetError()})};
    }
    return res.Get();
}

/// @return A shape with its origin at the feet
[[nodiscard]] static JPH::ShapeRefC make_shape(const capsule& of)
{
    const float radius = of.radius / units_per_meter;
    const float half_cylinder = of.height / units_per_meter / 2.0f - radius;
    const JPH::ShapeRefC shape = half_cylinder > 0.0f
                                     ? JPH::ShapeRefC{new JPH::CapsuleShape{half_cylinder, radius}}
                                     : JPH::ShapeRefC{new JPH::SphereShape{radius}};
    const JPH::Vec3 center{0.0f, std::max(half_cylinder, 0.0f) + radius, 0.0f};
    return new JPH::RotatedTranslatedShape{center, JPH::Quat::sIdentity(), shape};
}

struct physics_world::impl {
    explicit impl(const level& lvl)
        : mins(lvl.models.front().mins)
        , maxs(lvl.models.front().maxs)
    {
        // Only the hanging models collide with other bodies. The character isn't a body.
        static constexpr JPH::uint max_body_pairs = 1024;
        static constexpr JPH::uint max_contacts = 1024;
        system.Init(static_cast<JPH::uint>(lvl.models.size()), 0, max_body_pairs, max_contacts,
                    layers.broad_phase, *layers.object_vs_broad_phase, layers.pairs);

        std::size_t solid_count = 0;
        auto& bodies = system.GetBodyInterfaceNoLock();
        model_bodies.resize(lvl.models.size());
        for (const auto [i, mdl] : std::views::enumerate(lvl.models)) {
            const auto solids = build_solids(lvl, mdl);
            const JPH::ShapeRefC shape = make_shape(solids);
            if (shape == nullptr) {
                continue;
            }
            solid_count += solids.size();

            // The first one is the world, and the others can be moved
            const bool is_world = i == 0;
            JPH::BodyCreationSettings settings{
                shape, JPH::RVec3::sZero(), JPH::Quat::sIdentity(),
                is_world ? JPH::EMotionType::Static : JPH::EMotionType::Kinematic,
                is_world ? collision_layers::world : collision_layers::moving};
            const auto hanging = std::ranges::find(lvl.hanging_models, i, &hanging_model::model);
            const bool is_hanging = hanging != lvl.hanging_models.end();
            if (is_hanging) {
                settings.mMotionType = JPH::EMotionType::Dynamic;
                settings.mObjectLayer = collision_layers::hanging;
                settings.mOverrideMassProperties = JPH::EOverrideMassProperties::CalculateInertia;
                settings.mMassPropertiesOverride.mMass = hanging->mass * mass_scale;
                settings.mLinearDamping = hanging->linear_damping;
                settings.mAngularDamping = hanging->angular_damping;
            }
            settings.mUserData = static_cast<JPH::uint64>(i);
            model_bodies[i] = bodies.CreateAndAddBody(
                settings, is_hanging ? JPH::EActivation::Activate : JPH::EActivation::DontActivate);
            if (model_bodies[i].IsInvalid()) {
                throw std::runtime_error{"Too many bodies"};
            }
            if (is_hanging) {
                hanging_bodies.push_back({.model = hanging->model, .body = model_bodies[i]});
            }
        }
        for (const joint& j : lvl.joints) {
            const auto [first, second] = j.models;
            if (model_bodies[first].IsInvalid() || model_bodies[second].IsInvalid()) {
                continue;
            }
            JPH::DistanceConstraintSettings settings;
            settings.SetEmbedded();
            settings.mPoint1 = settings.mPoint2 = JPH::RVec3{to_jolt(j.position)};
            settings.mMinDistance = 0.0f;
            settings.mMaxDistance = rope_length / units_per_meter;
            system.AddConstraint(
                bodies.CreateConstraint(&settings, model_bodies[first], model_bodies[second]));
        }
        system.OptimizeBroadPhase();
        spdlog::debug("Physics: {} solids in {} bodies", solid_count, system.GetNumBodies());
    }

    [[nodiscard]] bool contains(const glm::vec3& p) const
    {
        return glm::all(glm::greaterThanEqual(p, mins)) && glm::all(glm::lessThanEqual(p, maxs));
    }

    [[nodiscard]] bool is_solid(const glm::vec3& p) const
    {
        JPH::AnyHitCollisionCollector<JPH::CollidePointCollector> hit;
        system.GetNarrowPhaseQuery().CollidePoint(JPH::RVec3{to_jolt(p)}, hit);
        return hit.HadHit();
    }

    [[nodiscard]] bool can_see(const glm::vec3& from, const glm::vec3& to) const
    {
        JPH::RayCastResult hit;
        return !system.GetNarrowPhaseQuery().CastRay(
            JPH::RRayCast{JPH::RVec3{to_jolt(from)}, to_jolt(to - from)}, hit);
    }

    /// @param shape From make_shape(const capsule&)
    [[nodiscard]] bool has_room(const JPH::Shape& shape, const glm::vec3& feet,
                                const JPH::BodyFilter& filter = {}) const
    {
        const auto transform =
            JPH::RMat44::sTranslation(JPH::RVec3{to_jolt(feet)} + shape.GetCenterOfMass());
        JPH::AnyHitCollisionCollector<JPH::CollideShapeCollector> hit;
        system.GetNarrowPhaseQuery().CollideShape(&shape, JPH::Vec3::sOne(), transform,
                                                  JPH::CollideShapeSettings{},
                                                  transform.GetTranslation(), hit, {}, {}, filter);
        return !hit.HadHit();
    }

    struct hanging_body {
        std::uint32_t model;
        JPH::BodyID body;
        pose previous = {}; // As of the last two steps
        pose current = {};
    };

    jolt_runtime runtime;
    collision_layers layers;
    JPH::PhysicsSystem system;
    std::vector<JPH::BodyID> model_bodies; // Invalid for the models without anything solid
    std::vector<hanging_body> hanging_bodies;
    JPH::TempAllocatorImplWithMallocFallback scratch{1024 * 1024};
    JPH::JobSystemSingleThreaded jobs{JPH::cMaxPhysicsJobs};
    glm::vec3 mins; // Of the world
    glm::vec3 maxs;
};

physics_world::physics_world(const level& lvl)
    : impl_(std::make_unique<impl>(lvl))
{
}

physics_world::~physics_world() = default;

std::optional<glm::vec3> physics_world::find_room(const glm::vec3& center, float eye_height,
                                                  const capsule& shape) const
{
    if (!impl_->contains(center) || impl_->is_solid(center)) {
        return std::nullopt;
    }

    // Mostly the floor is in the way, and sometimes a wall
    std::vector<glm::vec3> offsets;
    const float step = shape.radius / 2.0f;
    const int highest = static_cast<int>(std::ceil(eye_height / step)) + 1; // From the floor
    for (const auto [x, y, z] : std::views::cartesian_product(
             std::views::iota(-3, 4), std::views::iota(-4, highest + 1), std::views::iota(-3, 4))) {
        offsets.emplace_back(glm::vec3{x, y, z} * step);
    }
    std::ranges::stable_sort(offsets, {}, [](const glm::vec3& v) { return glm::dot(v, v); });

    const JPH::ShapeRefC jolt_shape = make_shape(shape);
    for (const glm::vec3& offset : offsets) {
        const glm::vec3 eye = center + offset;
        const glm::vec3 feet = eye - glm::vec3{0.0f, eye_height, 0.0f};
        if (impl_->has_room(*jolt_shape, feet) && impl_->can_see(center, eye)) {
            return feet;
        }
    }
    return std::nullopt;
}

void physics_world::move_model(std::uint32_t model, const pose& from, const pose& to,
                               std::chrono::duration<float> dt)
{
    const JPH::BodyID body = impl_->model_bodies.at(model);
    if (body.IsInvalid()) {
        return;
    }
    // This only sets the velocity, which is all that characters look at. In a level where nothing
    // hangs, step() doesn't move the body, so the next call has to put it in place.
    auto& bodies = impl_->system.GetBodyInterfaceNoLock();
    bodies.SetPositionAndRotation(body, JPH::RVec3{to_jolt(from.position)},
                                  to_jolt(from.orientation), JPH::EActivation::DontActivate);
    bodies.MoveKinematic(body, JPH::RVec3{to_jolt(to.position)}, to_jolt(to.orientation),
                         dt.count());
}

void physics_world::place_model(std::uint32_t model, const pose& at)
{
    const JPH::BodyID body = impl_->model_bodies.at(model);
    if (body.IsInvalid()) {
        return;
    }
    auto& bodies = impl_->system.GetBodyInterfaceNoLock();
    bodies.SetPositionRotationAndVelocity(body, JPH::RVec3{to_jolt(at.position)},
                                          to_jolt(at.orientation), JPH::Vec3::sZero(),
                                          JPH::Vec3::sZero());
}

void physics_world::step(std::chrono::duration<float> dt)
{
    if (impl_->hanging_bodies.empty()) {
        return;
    }
    // The only error is that there are too many contacts, and then some of them get ignored
    std::ignore = impl_->system.Update(dt.count(), 1, &impl_->scratch, &impl_->jobs);
    const auto& bodies = impl_->system.GetBodyInterfaceNoLock();
    for (impl::hanging_body& b : impl_->hanging_bodies) {
        JPH::RVec3 position;
        JPH::Quat orientation;
        bodies.GetPositionAndRotation(b.body, position, orientation);
        b.previous = std::exchange(b.current, {.position = from_jolt(JPH::Vec3{position}),
                                               .orientation = from_jolt(orientation)});
    }
}

void physics_world::place_models(float t, std::span<glm::mat4> transforms) const
{
    for (const impl::hanging_body& b : impl_->hanging_bodies) {
        transforms[b.model] = to_matrix(interpolate(b.previous, b.current, t));
    }
}

float physics_world::clear_distance(const glm::vec3& from, const glm::vec3& to) const
{
    JPH::RayCastResult hit; // Without a hit, the fraction is just above 1
    std::ignore = impl_->system.GetNarrowPhaseQuery().CastRay(
        JPH::RRayCast{JPH::RVec3{to_jolt(from)}, to_jolt(to - from)}, hit);
    return std::min(hit.mFraction, 1.0f) * glm::distance(from, to);
}

struct character::impl {
    impl(physics_world::impl& world, const glm::vec3& feet, const capsule& shape)
        : world(world)
        , size(shape)
    {
        JPH::CharacterVirtualSettings settings;
        settings.SetEmbedded();
        settings.mShape = make_shape(shape);
        // The solids touch each other, and the edges in between must not stop anyone
        settings.mEnhancedInternalEdgeRemoval = true;
        body = new JPH::CharacterVirtual{&settings, JPH::RVec3{to_jolt(feet)},
                                         JPH::Quat::sIdentity(), &world.system};
    }

    /// @brief Calls a member function of `body` with the filters, which always come last.
    template <typename... Args, typename Result, typename... Params>
    Result with_filters(Result (JPH::CharacterVirtual::*fn)(Params...), Args&&... args)
    {
        static constexpr auto layer = collision_layers::moving;
        return std::invoke(fn, *body, std::forward<Args>(args)...,
                           world.system.GetDefaultBroadPhaseLayerFilter(layer),
                           world.system.GetDefaultLayerFilter(layer), JPH::BodyFilter{},
                           JPH::ShapeFilter{}, world.scratch);
    }

    /// @brief Goes up a step that is in the way.
    /// @details CharacterVirtual::WalkStairs() looks at the normal of the surface that is in the
    /// way. At the edge of a step that can be the one of its top, which it has no reason to climb.
    /// That stops a capsule at steps as high as its radius. This looks at the contact instead.
    void walk_up(JPH::Vec3Arg missing, float step_height, std::chrono::duration<float> dt)
    {
        // Head straight at the step, and not along it
        const float length = missing.Length();
        JPH::Vec3 direction = missing / length;
        float best = 0.25f; // About 75 degrees
        bool is_blocked = false;
        for (const JPH::CharacterContact& c : body->GetActiveContacts()) {
            const JPH::Vec3 into{-c.mContactNormal.GetX(), 0.0f, -c.mContactNormal.GetZ()};
            if (!c.mHadCollision || !body->IsSlopeTooSteep(c.mContactNormal) || into.IsNearZero()) {
                continue;
            }
            if (const float cos = into.Normalized().Dot(missing) / length; cos > best) {
                best = cos;
                direction = into.Normalized();
                is_blocked = true;
            }
        }
        const JPH::RVec3 start = body->GetPosition();
        const JPH::RVec3 raised = start + JPH::Vec3{0.0f, step_height, 0.0f};
        if (!is_blocked || !world.has_room(*body->GetShape(), from_jolt(JPH::Vec3{raised}))) {
            return;
        }

        // Goes forward in the air, and then down
        const auto try_forward = [&](float distance) {
            body->SetPosition(raised);
            body->SetLinearVelocity(direction * (distance / dt.count()));
            with_filters(&JPH::CharacterVirtual::Update, dt.count(), JPH::Vec3::sZero());
            const JPH::Vec3 moved{body->GetPosition() - raised};
            static constexpr float tolerance = 0.01f;
            return moved.Dot(direction) > distance / 2.0f && moved.GetY() < tolerance &&
                   with_filters(&JPH::CharacterVirtual::StickToFloor,
                                JPH::Vec3{0.0f, -step_height - tolerance, 0.0f});
        };
        static constexpr float shortest = 0.02f;
        static constexpr float test_distance = 0.15f;
        const auto is_on_ground = [&] {
            return body->GetGroundState() == JPH::CharacterVirtual::EGroundState::OnGround;
        };
        // At first only the edge is underfoot, so find out whether there is a floor behind it
        if (!try_forward(test_distance) || !is_on_ground() ||
            !try_forward(std::max(length, shortest))) {
            body->SetPosition(start);
            with_filters(&JPH::CharacterVirtual::RefreshContacts);
        }
    }

    physics_world::impl& world;
    JPH::Ref<JPH::CharacterVirtual> body;
    capsule size;
    glm::vec3 velocity{0.0f};
};

bool physics_world::would_crush(std::uint32_t model, const pose& to, const character& who) const
{
    const JPH::BodyID body = impl_->model_bodies.at(model);
    if (body.IsInvalid()) {
        return false;
    }
    const auto& bodies = impl_->system.GetBodyInterfaceNoLock();
    JPH::TransformedShape door = bodies.GetTransformedShape(body);
    door.SetWorldTransform(JPH::RVec3{to_jolt(to.position)}, to_jolt(to.orientation),
                           JPH::Vec3::sOne());

    const JPH::CharacterVirtual& walker = *who.impl_->body;
    const JPH::RMat44 transform = walker.GetCenterOfMassTransform();
    JPH::ClosestHitCollisionCollector<JPH::CollideShapeCollector> hit; // The deepest one
    door.CollideShape(walker.GetShape(), JPH::Vec3::sOne(), transform, JPH::CollideShapeSettings{},
                      transform.GetTranslation(), hit);
    if (!hit.HadHit()) {
        return false;
    }

    // It doesn't matter if the model can push the character away
    const JPH::CollideShapeResult& res = hit.mHit;
    const JPH::Vec3 push =
        -res.mPenetrationAxis.NormalizedOr(JPH::Vec3::sZero()) * res.mPenetrationDepth;
    return !impl_->has_room(*walker.GetShape(), who.position() + from_jolt(push),
                            JPH::IgnoreSingleBodyFilter{body});
}

character::character(physics_world& world, const glm::vec3& feet, const capsule& shape)
    : impl_(std::make_unique<impl>(*world.impl_, feet, shape))
{
}

character::~character() = default;
character::character(character&&) noexcept = default;
character& character::operator=(character&&) noexcept = default;

void character::resize(const capsule& shape)
{
    if (shape == impl_->size) {
        return;
    }
    const float max_penetration = 1.5f * impl_->world.system.GetPhysicsSettings().mPenetrationSlop;
    const JPH::ShapeRefC jolt_shape = make_shape(shape);
    if (impl_->with_filters(&JPH::CharacterVirtual::SetShape, jolt_shape.GetPtr(),
                            max_penetration)) {
        impl_->size = shape;
    }
}

const capsule& character::size() const noexcept
{
    return impl_->size;
}

void character::move(const glm::vec3& velocity, float step_height, std::chrono::duration<float> dt)
{
    const float step = step_height / units_per_meter;
    JPH::CharacterVirtual::ExtendedUpdateSettings settings;
    settings.mStickToFloorStepDown = JPH::Vec3{0.0f, -step, 0.0f};
    settings.mWalkStairsStepUp = JPH::Vec3::sZero(); // See walk_up()

    const bool was_supported = impl_->body->IsSupported();
    const bool is_jumping = velocity.y > ground_velocity().y + 1.0f;
    const glm::vec3 before = position();
    impl_->body->SetLinearVelocity(to_jolt(velocity));
    // That gravity is the force on what is underfoot, which only gives way if it hangs
    impl_->with_filters(&JPH::CharacterVirtual::ExtendedUpdate, dt.count(),
                        impl_->world.system.GetGravity(), settings);
    if (was_supported && !impl_->body->IsSupported() && !is_jumping) {
        // ExtendedUpdate() never sticks to the floor on the way up, but something that hangs can
        // slow down meanwhile
        std::ignore = impl_->with_filters(&JPH::CharacterVirtual::StickToFloor,
                                          settings.mStickToFloorStepDown);
    }

    if (was_supported && velocity.y <= 0.0f && step > 0.0f) {
        const glm::vec3 wanted = glm::vec3{velocity.x, 0.0f, velocity.z} * dt.count();
        const float missing = 1.0f - glm::dot(position() - before, wanted) /
                                         std::max(glm::dot(wanted, wanted), 1e-6f);
        if (wanted != glm::vec3{0.0f} && missing > 0.3f) {
            impl_->walk_up(to_jolt(wanted * std::min(missing, 1.0f)), step, dt);
        }
    }
    impl_->velocity = (position() - before) / dt.count();
}

glm::vec3 character::position() const
{
    return from_jolt(JPH::Vec3{impl_->body->GetPosition()});
}

glm::vec3 character::velocity() const noexcept
{
    return impl_->velocity;
}

glm::vec3 character::ground_velocity() const
{
    impl_->body->UpdateGroundVelocity();
    return from_jolt(impl_->body->GetGroundVelocity());
}

bool character::is_on_ground() const
{
    return impl_->body->GetGroundState() == JPH::CharacterVirtual::EGroundState::OnGround;
}

} // namespace gdemo
