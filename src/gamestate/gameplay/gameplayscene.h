#pragma once

#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include <glm/glm.hpp>

#include "display/scene.h"
#include "geometry/voxelray.h"

#include "property/property.h"


class GamePlay;
class VoxelRenderer;
class SoundManager;
class CameraHead;
class FrameBuffer;
class Blitter;
class RenderPipeline;
class Player;
class Ship;
class Starfield;
class VoxelCluster;
class WorldTreeRenderer;
#ifndef VOXELLANCER_HEADLESS_SERVER
#include "protocol/serverprotocol.h"
class HudOverlay;
#include "ui/hud/combatcontacts.h"
#include "ui/hud/combathud.h"
#include "ui/hud/combattargets.h"
class DeveloperConsole;
namespace conquest { class ConquestMap; }
#include "voxeleffect/combateffects.h"
class CombatEffectRenderer;
#endif

class GamePlayScene: public Scene {
public:
    GamePlayScene(GamePlay& gamePlay);
    virtual ~GamePlayScene();

   virtual void update(float deltaSec) override;

    bool worldTreeRendererEnabled() const;
    void setWorldTreeRendererEnabled(bool enabled);
    void setFps(float fps);
#ifndef VOXELLANCER_HEADLESS_SERVER
    HudOverlay& hudOverlay();
    bool stationKey(int key);
    // Target cycling and panel toggles of the Conquest combat HUD; true when the key was used.
    bool combatKey(int key, int mods);
    // Next (1) or previous (-1) enemy by distance.
    void cycleCombatTarget(int step);
    // Selects the enemy under the crosshair, if any.
    void targetAtCrosshair();
    bool stationMouse(int button, int action, glm::vec2 pointer);
    void stationScroll(double offset);
    bool closeEquipment();
    bool developerConsoleVisible() const;
    void applyDeveloperConfiguration();
    // The target whose lead cue is under the crosshair; firing then leads it.
    std::optional<voxellancer::protocol::EntityId> leadTarget() const;
    std::optional<CrosshairAim> remoteAimPoint(
        const glm::vec3& origin, const glm::vec3& direction) const;
#endif


protected:
    GamePlay& m_gamePlay;

    std::shared_ptr<VoxelRenderer> m_voxelRenderer;
    std::shared_ptr<Starfield> m_starField;

    bool m_worldTreeRendererEnabled;
    std::unique_ptr<WorldTreeRenderer> m_worldTreeRenderer;

    Property<glm::vec3> m_defaultLightDir;
    float m_fps;
#ifndef VOXELLANCER_HEADLESS_SERVER
    mutable std::unique_ptr<HudOverlay> m_hudOverlay;
    mutable std::unique_ptr<DeveloperConsole> m_developerConsole;
    mutable bool m_worldPaused = false;
    mutable std::chrono::steady_clock::time_point m_worldChanged{};
    std::unique_ptr<CombatHud> m_combatHud;
    std::optional<voxellancer::protocol::EntityId> m_selectedTarget;
    std::optional<CombatContacts> m_combatContacts; // Of the current frame.
    mutable std::vector<CombatHudContact> m_hudContacts; // As last drawn.
    mutable float m_hudAspect = 1.6f;
    std::unique_ptr<conquest::ConquestMap> m_conquestMap;
    bool m_conquestMapShown = false;
    std::unique_ptr<CombatEffectRenderer> m_effectRenderer;
    float m_effectPreviewTime = 0;
    struct RemoteVoxelProxy;
    std::vector<std::unique_ptr<RemoteVoxelProxy>> m_remoteVoxelProxies;
    std::unordered_map<std::uint64_t, RemoteVoxelProxy*> m_remoteVoxelProxyIndex;
    std::unordered_set<std::uint64_t> m_pendingRemoteContentKeys;
    bool m_remotePreviewWasActive = false;
    bool m_remoteContentSyncNeeded = true;
    struct LeadCue {
        voxellancer::protocol::EntityId actor;
        voxellancer::protocol::EntityId target;
        glm::vec3 point;
    };
    mutable std::optional<LeadCue> m_leadCue;
    struct ShieldSurfaceCache {
        const VoxelCluster* cluster = nullptr;
        std::uint64_t voxelRevision = 0;
        std::size_t voxelCount = 0;
        ShieldType type = ShieldType::None;
        std::shared_ptr<const std::vector<ShieldEffectPoint>> points;
    };
    std::unordered_map<std::uint64_t, ShieldSurfaceCache> m_shieldSurfaceCache;
    void updateRemoteVoxelProxies();
    void updateRemoteInfoOverlay();
    // Sources of the combat HUD: server snapshots in a networked game, otherwise the local world.
    std::optional<CombatContacts> combatContacts() const;
    std::optional<CombatShipDetails> combatShipDetails(voxellancer::protocol::EntityId id) const;
    std::vector<CombatGun> combatGuns(const CombatContact& own, const CombatShipDetails& details) const;
    void drawCombatContacts(const Camera& camera) const;
    void drawTargetModules(const Camera& camera, const voxellancer::protocol::EntitySnapshot& target,
        const CombatShipDetails& details, const glm::vec2& legend) const;
    bool conquestCombat() const;
    // The combat HUD serves Conquest fights and the gun range, which is the same practice combat UI.
    bool combatHud() const;
    CombatHudShip combatHudShip(const CombatContact& contact,
        const std::optional<CombatShipDetails>& details, bool own) const;
    std::vector<TargetCandidate> combatTargetCandidates() const;
    bool targetingAvailable() const;
    void updateCombatTarget();
    void selectCombatTarget(std::optional<voxellancer::protocol::EntityId> target);
    void updateCombatEffects();
    void drawEffectPreview() const;
#endif


    void drawImpl(const Camera& camera) const override;
};
