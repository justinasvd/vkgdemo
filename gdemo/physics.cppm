// SPDX-FileCopyrightText: 2027 Justinas V. Daugmaudis
// SPDX-License-Identifier: BSL-1.0

export module gdemo:physics;

import std;
import glm;
import :level;
import :pose;

/// @brief Collision detection, in the units of the level.
/// @details Jolt does the work, but only physics.cpp knows that.
namespace gdemo
{

/// @brief An upright capsule.
export struct capsule {
    float radius;
    float height; // With both of its ends. At least a sphere is left if it is too small.

    friend bool operator==(const capsule&, const capsule&) = default;
};

export class character;

/// @brief What is solid in a level. Every model is a body of its own.
export class physics_world
{
public:
    explicit physics_world(const level& lvl);
    ~physics_world();

    // The characters refer to it
    physics_world(physics_world&&) = delete;
    physics_world& operator=(physics_world&&) = delete;

    /// @brief Looks for the closest place to stand or fall, if there is no room at the wanted one.
    /// @param center Has to be a point that can be seen from the new place
    /// @param eye_height The height of `center` above the feet
    /// @return The position of the feet, or nothing if `center` is inside of a solid or outside of
    /// the level, or if it is too narrow there
    [[nodiscard]] std::optional<glm::vec3> find_room(const glm::vec3& center, float eye_height,
                                                     const capsule& shape) const;

    /// @brief Moves a model steadily from one place to another. Characters are carried along and
    /// pushed away when they move for the same time. Then comes the next step.
    /// @param from Where it has to be by now. At rest, a model is at pose{}.
    void move_model(std::uint32_t model, const pose& from, const pose& to,
                    std::chrono::duration<float> dt);

    /// @brief Puts a model somewhere, and leaves it at rest there.
    void place_model(std::uint32_t model, const pose& at);

    /// @brief Lets the hanging models swing, and moves the other ones to where move_model() said.
    /// This comes last in a step, after the characters, who push the hanging models.
    void step(std::chrono::duration<float> dt);

    /// @brief Puts the hanging models in place for a frame.
    /// @param t How far the time is from the last step but one, 0, to the last one, 1
    /// @param transforms One for each model of the level
    void place_models(float t, std::span<glm::mat4> transforms) const;

    /// @brief Whether a model would leave a character no room to get out of its way.
    /// @param to Close to where the model is now
    [[nodiscard]] bool would_crush(std::uint32_t model, const pose& to, const character& who) const;

    /// @return How far it is to the first solid on the way from one point to another, or how far
    /// these are apart if there is none
    [[nodiscard]] float clear_distance(const glm::vec3& from, const glm::vec3& to) const;

private:
    friend class character;

    struct impl;
    std::unique_ptr<impl> impl_;
};

/// @brief A body that only goes where it is told to, but slides along walls and walks up steps.
export class character
{
public:
    /// @param feet From physics_world::find_room()
    character(physics_world& world, const glm::vec3& feet, const capsule& shape);
    ~character();
    character(character&&) noexcept;
    character& operator=(character&&) noexcept;

    /// @brief Changes the size, unless there is no room for it. The feet stay where they are.
    void resize(const capsule& shape);

    [[nodiscard]] const capsule& size() const noexcept;

    /// @param velocity In units per second. It needs no downward part to stay on the ground.
    /// @param step_height Of the highest step that can be walked up or down
    void move(const glm::vec3& velocity, float step_height, std::chrono::duration<float> dt);

    /// @return The position of the feet
    [[nodiscard]] glm::vec3 position() const;

    /// @brief How fast the last move() really was.
    [[nodiscard]] glm::vec3 velocity() const noexcept;

    /// @brief How fast that is moving which it stands on.
    [[nodiscard]] glm::vec3 ground_velocity() const;

    /// @brief Whether it stands on something that isn't too steep.
    [[nodiscard]] bool is_on_ground() const;

private:
    friend class physics_world;

    struct impl;
    std::unique_ptr<impl> impl_;
};

} // namespace gdemo
