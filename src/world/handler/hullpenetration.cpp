#include "hullpenetration.h"

#include <algorithm>
#include <cmath>
#include <unordered_set>
#include <vector>

#include "collision/collisiondetector.h"
#include "equipment/weapons/projectile.h"
#include "geometry/capsule.h"
#include "geometry/segment.h"
#include "geometry/sphere.h"
#include "utils/cellorder.h"
#include "voxel/voxel.h"
#include "voxel/voxeltreequery.h"
#include "worldobject/worldobject.h"

namespace {
    constexpr std::size_t MaxPropagationRecipients = 12;
    constexpr float MinBudget = 1e-6f;

    struct Surface {
        Voxel* voxel;
        float distance;
    };

    class HullPenetration {
    public:
        HullPenetration(WorldObject& target, const WeaponProfile& profile,
            const glm::vec3& point, const glm::vec3& direction) :
            m_target(target), m_profile(profile), m_point(point), m_direction(direction),
            m_scale(target.transform().scale()),
            m_origin(point - direction * (0.001f * m_scale)),
            m_localOrigin(target.transform().inverseApplyTo(m_origin))
        {
        }

        std::list<DamageImpact> run(Voxel& hit, float budget) {
            const float spent = damage(hit, budget);
            const float remaining = std::max(0.0f, budget - spent) * m_profile.propagationFraction;
            if (m_destroyed.count(&hit) && m_profile.radius > 0 && remaining > MinBudget)
                propagate(remaining);
            return std::move(m_impacts);
        }

    private:
        float materialDamage(const Voxel& voxel) const {
            return voxel.armored() ? m_profile.armor : m_profile.normal;
        }

        // Deals the damage the budget allows and returns the share of the budget this took.
        float damage(Voxel& voxel, float budget) {
            const float capacity = materialDamage(voxel) * budget;
            const float dealt = capacity >= voxel.hp() - 1e-4f ? voxel.hp() : capacity;
            m_impacts.emplace_back(&m_target, &voxel, m_direction * dealt, 0.0f, true);
            m_impacts.back().setDamage(dealt);
            m_affected.insert(&voxel);
            if (dealt >= voxel.hp() - 1e-4f) m_destroyed.insert(&voxel);
            return dealt / materialDamage(voxel);
        }

        // Each round shares the budget among the voxels in sight; those that break open up the next ones.
        void propagate(float remaining) {
            const std::vector<Surface> candidates = voxelsInReach();
            while (remaining > MinBudget && m_affected.size() < MaxPropagationRecipients) {
                const std::vector<Surface> surfaces = exposed(candidates);
                float totalWeight = 0;
                for (const auto& surface : surfaces) totalWeight += weight(surface);
                if (totalWeight <= 0) break;

                float overflow = 0;
                for (const auto& surface : surfaces) {
                    const float share = remaining * weight(surface) / totalWeight;
                    const float spent = damage(*surface.voxel, share);
                    if (m_destroyed.count(surface.voxel)) overflow += std::max(0.0f, share - spent);
                }
                remaining = overflow * m_profile.propagationFraction;
            }
        }

        float weight(const Surface& surface) const {
            return 1 - surface.distance / m_profile.radius;
        }

        // The voxels inside the propagation cone, nearest first.
        std::vector<Surface> voxelsInReach() {
            const Sphere area(m_point, m_profile.radius * m_scale);
            const auto localRayEnd = m_target.transform().inverseApplyTo(
                m_point + m_direction * (m_profile.radius * m_scale));
            const float angleLimit = std::cos(glm::radians(m_profile.propagationAngle * 0.5f));
            std::vector<Surface> candidates;
            for (auto* voxel : VoxelTreeQuery(&m_target.collisionDetector().voxelTree(), &area)
                                   .intersectingVoxels()) {
                const auto offset = voxel->position() - m_point;
                const float length = glm::length(offset);
                const float distance = length / m_scale;
                if (distance >= m_profile.radius) continue;
                if (m_profile.propagationAngle < 360 && length > 1e-6f) {
                    float t;
                    // A narrow cone must still reach voxels crossed off-center by its axis.
                    const bool onAxis = segmentIntersectsVoxel(
                        m_localOrigin, localRayEnd, voxel->cell(), 0.5f, t);
                    if (!onAxis && glm::dot(offset / length, m_direction) + 1e-6f < angleLimit) continue;
                }
                candidates.push_back({voxel, distance});
            }
            std::sort(candidates.begin(), candidates.end(), [](const Surface& a, const Surface& b) {
                return a.distance != b.distance ? a.distance < b.distance
                                                : cellLess(a.voxel->cell(), b.voxel->cell());
            });
            return candidates;
        }

        // Voxels not damaged yet that the point of impact can see, as many as may still take part.
        std::vector<Surface> exposed(const std::vector<Surface>& candidates) {
            std::vector<Surface> surfaces;
            const std::size_t limit = MaxPropagationRecipients - m_affected.size();
            for (const auto& candidate : candidates) {
                if (m_affected.count(candidate.voxel) || hidden(*candidate.voxel)) continue;
                surfaces.push_back(candidate);
                if (surfaces.size() == limit) break;
            }
            return surfaces;
        }

        bool hidden(const Voxel& voxel) {
            const glm::vec3 cell(voxel.cell());
            const auto nearest = glm::clamp(m_localOrigin, cell - glm::vec3(0.5f), cell + glm::vec3(0.5f));
            const auto toOrigin = m_localOrigin - nearest;
            const auto localSurface = glm::length(toOrigin) > 1e-6f
                ? nearest + glm::normalize(toOrigin) * 0.001f : nearest;
            const auto sight = Capsule::fromTo(
                m_origin, m_target.transform().applyTo(localSurface), 0.001f * m_scale);
            for (auto* obstacle : VoxelTreeQuery(&m_target.collisionDetector().voxelTree(), &sight)
                                      .intersectingVoxels()) {
                float t;
                if (obstacle != &voxel && !m_destroyed.count(obstacle) &&
                    segmentIntersectsVoxel(m_localOrigin, localSurface, obstacle->cell(), 0.5f, t)) return true;
            }
            return false;
        }

        WorldObject& m_target;
        const WeaponProfile& m_profile;
        const glm::vec3 m_point;
        const glm::vec3 m_direction;
        const float m_scale;
        // Just outside the hull, in front of the point of impact.
        const glm::vec3 m_origin;
        const glm::vec3 m_localOrigin;
        std::list<DamageImpact> m_impacts;
        std::unordered_set<Voxel*> m_affected;
        std::unordered_set<Voxel*> m_destroyed;
    };
}

std::list<DamageImpact> penetrateHull(WorldObject& target, Voxel& hit, const WeaponProfile& profile,
    float budget, const glm::vec3& point, const glm::vec3& direction) {
    return HullPenetration(target, profile, point, direction).run(hit, budget);
}
