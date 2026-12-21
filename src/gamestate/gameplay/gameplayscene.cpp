#include "gameplayscene.h"
#include "scenarios/aiduelscenario.h"
#include "scenarios/weaponrangescenario.h"

#include <sstream>
#include <iomanip>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iterator>
#include <limits>
#include <unordered_map>
#include <unordered_set>

#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <GL/glew.h>
#include <GLFW/glfw3.h>
#include <glow/logging.h>
#include <glow/Program.h>

#include "benchmark/benchmarkprofiler.h"
#include "camera/camera.h"
#include "camera/camerahead.h"
#include "client/remotevoxelvisuals.h"
#include "client/remotevoxelgeometry.h"

#include "display/rendering/starfield.h"
#include "display/rendering/skybox.h"
#include "display/rendering/worldtreerenderer.h"

#include "equipment/shield.h"
#include "equipment/shieldslot.h"
#include "equipment/shieldtype.h"
#include "equipment/weaponcatalog.h"
#include "ai/character.h"
#include "factions/factionmatrix.h"
#include "factions/factionrelation.h"
#include "gamestate/gameplay/gameplay.h"
#include "gamestate/game.h"
#include "gamestate/gameplay/input/gameplayfreecaminput.h"
#include "gamestate/gameplay/running/gameplayrunning.h"

#include "geometry/viewport.h"
#include "geometry/sphere.h"
#include "geometry/ray.h"
#include "geometry/voxelray.h"

#include "resource/clustercache.h"
#include "sound/soundmanager.h"

#include "ui/hud/hud.h"
#include "campaign/conquest/conquestclient.h"
#include "campaign/conquest/conquestsession.h"
#include "campaign/conquest/ui/conquestmap.h"
#include "campaign/conquest/ui/conquestmapview.h"
#include "campaign/conquest/ui/conqueststation.h"
#include "ui/hud/combathud.h"
#include "ui/hud/combattargets.h"
#include "ui/hud/hudoverlay.h"
#include "ui/contactmarker.h"
#include "ui/tuningmodel.h"
#include "campaign/conquest/conquestloadout.h"
#include "voxeleffect/combateffects.h"
#include "voxeleffect/combateffectrenderer.h"
#include "equipment/weapons/bullet.h"
#include "worldobject/worldobjectinfo.h"
#include "physics/physics.h"
#include "world/worldlogic.h"
#include "utils/safenormalize.h"
#include "ui/uifont.h"
#include "ui/voxelfontconstants.h"

#include "voxel/voxelrenderer.h"
#include "voxel/voxelclusterbounds.h"
#include "voxel/voxelaimselection.h"
#include "voxeleffect/voxelparticleengine.h"
#include "voxeleffect/voxelparticlesetup.h"
#include "voxel/voxel.h"
#include "voxel/voxelcluster.h"
#include "voxeleffect/voxelexplosiongenerator.h"

#include "world/world.h"
#include "worldobject/ship.h"
#include "worldobject/worldobject.h"
#include "worldobject/worldobjectcomponents.h"
#include "worldobject/helper/hardpointaimhelper.h"

#include "player.h"

namespace {
    std::uint64_t remoteEntityKey(voxellancer::protocol::EntityId entity) {
        return (static_cast<std::uint64_t>(entity.index) << 32) |
            static_cast<std::uint64_t>(entity.generation);
    }
}

struct GamePlayScene::RemoteVoxelProxy {
    voxellancer::protocol::EntityId id;
    std::unique_ptr<VoxelCluster> cluster;
    std::vector<voxellancer::protocol::EntityVoxelState> voxelStates;
    std::vector<voxellancer::protocol::EntityEquipmentState> equipmentStates;
    std::unordered_map<std::string, float> projectileOffsets;
    std::string definitionKey;
    std::uint64_t geometryRevision = 0;
    ShieldType shieldType = ShieldType::None;
};

GamePlayScene::GamePlayScene(GamePlay& gamePlay):
    m_gamePlay(gamePlay),
    m_voxelRenderer(VoxelRenderer::instance()),
    m_starField(std::make_shared<Starfield>()),
    m_worldTreeRendererEnabled(false),
    m_worldTreeRenderer(new WorldTreeRenderer([this]() -> World& { return m_gamePlay.world(); })),
    m_defaultLightDir("vfx.lightdir"),
    m_fps(0.0f)
    , m_hudOverlay(new HudOverlay())
    , m_combatHud(new CombatHud())
{
    m_hudOverlay->setMinimized(true);
    m_hudOverlay->setVisible(true);
    m_hudOverlay->setFocusChangedCallback(
        [this]() { m_gamePlay.refreshMouseCursorMode(); });
    m_effectRenderer = std::make_unique<CombatEffectRenderer>();
    m_conquestMap = std::make_unique<conquest::ConquestMap>([this] { m_gamePlay.launchConquestCombat(); });
    m_tuning = std::make_unique<TuningModel>(m_gamePlay.game()->settings(), m_gamePlay.world().combatEffects(), m_gamePlay.mapEffects(), [this]() -> World& { return m_gamePlay.world(); });
    m_virtualMap = std::make_unique<conquest::ConquestMap>([] {});
    m_virtualMap->station().setTuning(m_tuning.get());
    addRenderPass(m_starField, 0);
}

GamePlayScene::~GamePlayScene() = default;

void GamePlayScene::update(float deltaSec) {
    m_starField->update(deltaSec, m_gamePlay.cameraHead().position());
    m_effectPreviewTime += deltaSec;
    updateRemoteVoxelProxies();
    updateRemoteInfoOverlay();
    const bool servicesWereVisible = m_virtualOpen;
    if (m_virtualOpen && !m_gamePlay.running().localScenarioActive() && !m_gamePlay.conquestMapVisible())
        closeVirtualBase(false);
    if (m_virtualOpen) {
        m_hudOverlay->setVisible(false);
        m_gamePlay.setMouseCursorFree(true);
    } else if (servicesWereVisible) {
        m_gamePlay.setMouseCursorFree(false);
    }
    updateCombatTarget();
    m_gamePlay.world().player().hud().setStatusLabels(!combatHud());
    const bool conquestMap = m_gamePlay.conquestMapVisible();
    if (conquestMap) m_gamePlay.setMouseCursorFree(true);
    else if (m_conquestMapShown) m_gamePlay.setMouseCursorFree(false);
    m_conquestMapShown = conquestMap;
    updateCombatEffects();
}

void GamePlayScene::applyDeveloperConfiguration() {
    if (!m_gamePlay.running().remotePreviewActive())
        m_tuning->refresh(m_gamePlay.world());
}

bool GamePlayScene::stationKey(int key) {
#ifndef __EMSCRIPTEN__
    if (auto* client = m_gamePlay.conquestClient(); client && client->inLobby()) {
        if (key == GLFW_KEY_ENTER) client->setReady(!client->isReady());
        return key == GLFW_KEY_ENTER;
    }
    if (auto* client = m_gamePlay.conquestClient(); client && client->ready() && client->joinOffers() &&
        m_gamePlay.conquest()->mode() == conquest::ConquestSession::Mode::Map) {
        using Assist = conquest::ConquestSession::Assist;
        const bool wingman = key == GLFW_KEY_7, watch = key == GLFW_KEY_8, fleet = key == GLFW_KEY_9;
        const auto bit = wingman ? 1 : watch ? 2 : 4;
        if ((wingman || watch || fleet) && (client->joinOffers() & bit)) {
            client->joinFight(wingman ? Assist::Wingman : watch ? Assist::Spectator : Assist::Fleet);
            return true;
        }
    }
#endif
    // F3 opens the developer menu (the virtual base) in any mode, over the campaign map too.
    if (key == GLFW_KEY_F3) {
        if (m_virtualOpen) closeVirtualBase(true);
        else openVirtualBase();
        return true;
    }
    if (m_virtualOpen) {
        m_virtualMap->key(key, *m_virtualBase);
        if (m_virtualBase->mode() != conquest::ConquestSession::Mode::Docked) closeVirtualBase(true);
        return true;
    }
    if (m_gamePlay.conquestMapVisible()) return m_conquestMap->key(key, *m_gamePlay.conquest());
    return false;
}

namespace {
    // What the practice fighter is fitted with, to see whether the base changed it.
    std::string fitOf(const conquest::OwnedShip& ship) {
        std::string fit = std::to_string(ship.hull) + ":" + std::to_string(ship.shield) + std::to_string(ship.energy) +
            std::to_string(ship.thruster) + std::to_string(ship.launcher);
        for (const auto* gear : {&ship.shieldGear, &ship.energyGear, &ship.thrusterGear})
            fit += "/" + std::to_string(gear->mk) + "." + std::to_string(gear->mod);
        for (std::size_t i = 0; i < ship.weapons.size(); ++i)
            fit += "|" + std::to_string(ship.weapons[i]) + "." + std::to_string(ship.weaponGearAt(i).mk) + "." +
                std::to_string(ship.weaponGearAt(i).mod);
        for (const auto& stack : ship.rocketStock) fit += "#" + std::to_string(stack.type) + "x" + std::to_string(stack.count);
        return fit;
    }
}

bool GamePlayScene::inCampaign() const {
    return m_gamePlay.conquest() || m_gamePlay.running().remotePreviewActive();
}

void GamePlayScene::openVirtualBase() {
    if (!m_virtualBase) m_virtualBase = std::make_unique<conquest::ConquestSession>(1);
    m_virtualBase->enterVirtualBase(conquest::hullByKey("bolt"));
    if (!inCampaign() && !m_gamePlay.running().localScenarioActive()) {
        m_rangeFit = fitOf(m_virtualBase->ships().front());
        m_gamePlay.setRangeLoadout(conquest::toLoadout(m_virtualBase->ships().front()));
        m_gamePlay.startLocalScenario(WeaponRangeScenario::ScenarioId);
    }
    if (m_rangeFit.empty()) m_rangeFit = fitOf(m_virtualBase->ships().front());
    if (m_gamePlay.freecamActive()) m_gamePlay.setFreecamActive(false);
    m_tuning->setActive(true);
    m_virtualOpen = true;
    m_gamePlay.setMouseCursorFree(true);
}

void GamePlayScene::closeVirtualBase(bool apply) {
    m_virtualOpen = false;
    m_tuning->setActive(false);
    m_gamePlay.setMouseCursorFree(false);
    // In a campaign the base only looks around; the running fight or map stays as it is.
    if (!apply || !m_virtualBase || inCampaign()) return;
    const auto& ship = m_virtualBase->ships().front();
    if (fitOf(ship) == m_rangeFit) return;
    m_rangeFit = fitOf(ship);
    m_gamePlay.setRangeLoadout(conquest::toLoadout(ship));
    m_gamePlay.startLocalScenario(WeaponRangeScenario::ScenarioId);
}

void GamePlayScene::stationScroll(double offset) {
    if (m_virtualOpen) m_virtualMap->scroll(offset, *m_virtualBase);
    else if (m_gamePlay.conquestMapVisible()) m_conquestMap->scroll(offset, *m_gamePlay.conquest());
}

bool GamePlayScene::stationMouse(int button, int action, glm::vec2 pointer) {
    if (m_virtualOpen) {
        m_virtualMap->mouse(button, action, pointer, *m_virtualBase);
        if (m_virtualBase->mode() != conquest::ConquestSession::Mode::Docked) closeVirtualBase(true);
        return true;
    }
    if (m_gamePlay.conquestMapVisible())
        return m_conquestMap->mouse(button, action, pointer, *m_gamePlay.conquest());
    return false;
}

bool GamePlayScene::closeEquipment() {
    if (!m_virtualOpen) return false;
    closeVirtualBase(true);
    return true;
}

bool GamePlayScene::virtualBaseVisible() const {
    return m_virtualOpen;
}

void GamePlayScene::updateRemoteVoxelProxies() {
    BenchmarkCpuScope updateScope(BenchmarkMetric::ClientReplicaUpdate);
    GamePlayRunning& running = m_gamePlay.running();
    const auto& snapshots = running.remoteReplicaSnapshots();
    const auto& contents = running.remoteEntityContents();
    const bool remotePreviewActive = running.remotePreviewActive();
    const bool syncAllContents = m_remoteContentSyncNeeded ||
        (remotePreviewActive && !m_remotePreviewWasActive);
    if (remotePreviewActive && !m_remotePreviewWasActive) {
        m_remoteVoxelProxies.clear();
        m_remoteVoxelProxyIndex.clear();
        m_pendingRemoteContentKeys.clear();
    }
    m_remotePreviewWasActive = remotePreviewActive;
    m_remoteContentSyncNeeded = !remotePreviewActive;

    std::unordered_map<std::uint64_t, const voxellancer::protocol::EntitySnapshot*>
        snapshotsById;
    snapshotsById.reserve(snapshots.size());
    for (const auto& snapshot : snapshots) {
        snapshotsById.emplace(remoteEntityKey(snapshot.id), &snapshot);
    }
    CombatCueBudget combatCues;
    const auto actor = running.remotePreviewSnapshot();
    const bool cockpit = actor && !m_gamePlay.freecamActive();
    const glm::vec3 listener = m_gamePlay.freecamActive() ?
        m_gamePlay.freecamInput().cameraHead().position() :
        m_gamePlay.world().player().cameraHead().position();
    const auto queueCue = [&](voxellancer::protocol::EntityId id, CombatCueKind kind,
                             const glm::vec3& localPosition) {
        const auto key = remoteEntityKey(id);
        const auto snapshot = snapshotsById.find(key);
        const auto proxy = m_remoteVoxelProxyIndex.find(key);
        if (snapshot == snapshotsById.end() || proxy == m_remoteVoxelProxyIndex.end() ||
            !proxy->second->cluster) return;
        const auto& state = *snapshot->second;
        const glm::vec3 position = state.position +
            state.orientation * ((localPosition - proxy->second->cluster->transform().center()) * state.scale);
        const auto offset = position - listener;
        const bool personal = cockpit && id == actor->id;
        combatCues.submit({key, kind, position, personal, glm::dot(offset, offset)});
    };

    const auto updateProxyContent = [this, &snapshotsById](
        const voxellancer::protocol::EntityContentSnapshot& content)
    {
        const std::uint64_t key = remoteEntityKey(content.id);
        if (snapshotsById.find(key) == snapshotsById.end()) {
            return;
        }

        auto proxyEntry = m_remoteVoxelProxyIndex.find(key);
        if (proxyEntry == m_remoteVoxelProxyIndex.end()) {
            auto created = std::make_unique<RemoteVoxelProxy>();
            created->id = content.id;
            RemoteVoxelProxy* proxy = created.get();
            m_remoteVoxelProxies.push_back(std::move(created));
            proxyEntry = m_remoteVoxelProxyIndex.emplace(key, proxy).first;
        }
        RemoteVoxelProxy& proxy = *proxyEntry->second;

        bool rebuildCluster = !proxy.cluster ||
            proxy.voxelStates.size() != content.voxels.size() ||
            proxy.equipmentStates != content.equipment;
        if (!rebuildCluster) {
            for (std::size_t index = 0; index < content.voxels.size(); ++index) {
                const auto& previous = proxy.voxelStates[index];
                const auto& current = content.voxels[index];
                Voxel* proxyVoxel = proxy.cluster->voxel(current.cell);
                if (previous.cell != current.cell ||
                    previous.color != current.color ||
                    previous.density != current.density ||
                    previous.maxHP != current.maxHP ||
                    current.hp > previous.hp ||
                    proxyVoxel == nullptr) {
                    rebuildCluster = true;
                    break;
                }
            }
        }

        if (rebuildCluster) {
            auto cluster = std::make_unique<VoxelCluster>(1.0f);
            for (const auto& voxel : content.voxels) {
                const Visuals visuals =
                    remoteVoxelVisuals(voxel, content.equipment);
                Voxel* proxyVoxel = new Voxel(
                    voxel.cell,
                    visuals.color(),
                    voxel.density,
                    voxel.maxHP,
                    visuals.emissiveness());
                proxyVoxel->applyDamage(voxel.maxHP - voxel.hp);
                cluster->addVoxel(proxyVoxel);
            }
            cluster->transform().setCenter(remoteVoxelCenter(content.voxels));
            proxy.cluster = std::move(cluster);
        } else {
            for (const auto& voxel : content.voxels) {
                Voxel* proxyVoxel = proxy.cluster->voxel(voxel.cell);
                if (voxel.hp < proxyVoxel->hp()) {
                    proxyVoxel->applyDamage(proxyVoxel->hp() - voxel.hp);
                }
            }
        }
        proxy.voxelStates = content.voxels;
        proxy.equipmentStates = content.equipment;
        proxy.definitionKey = content.definitionKey;
        if (rebuildCluster) ++proxy.geometryRevision;
        proxy.shieldType = content.shieldType;
    };

    const auto changedContents = running.drainRemoteEntityContentChanges();
    std::unordered_set<std::uint64_t> removedContentIds;
    if (!remotePreviewActive) {
        m_pendingRemoteContentKeys.clear();
    } else {
        if (syncAllContents) {
            m_pendingRemoteContentKeys.clear();
            for (const auto& content : contents) {
                m_pendingRemoteContentKeys.insert(remoteEntityKey(content.id));
            }
        } else {
            for (const auto id : changedContents) {
                m_pendingRemoteContentKeys.insert(remoteEntityKey(id));
            }
        }
    }
    if (!m_pendingRemoteContentKeys.empty()) {
        std::unordered_map<std::uint64_t,
            const voxellancer::protocol::EntityContentSnapshot*> contentsById;
        contentsById.reserve(contents.size());
        for (const auto& content : contents) {
            contentsById.emplace(remoteEntityKey(content.id), &content);
        }
        for (auto pending = m_pendingRemoteContentKeys.begin();
             pending != m_pendingRemoteContentKeys.end();) {
            const std::uint64_t key = *pending;
            const auto content = contentsById.find(key);
            if (content == contentsById.end()) {
                removedContentIds.insert(key);
                pending = m_pendingRemoteContentKeys.erase(pending);
                continue;
            }
            if (snapshotsById.find(key) == snapshotsById.end()) {
                ++pending;
                continue;
            }
            updateProxyContent(*content->second);
            pending = m_pendingRemoteContentKeys.erase(pending);
        }
    }

    for (const std::uint64_t key : removedContentIds) {
        m_remoteVoxelProxyIndex.erase(key);
    }
    m_remoteVoxelProxies.erase(
        std::remove_if(
            m_remoteVoxelProxies.begin(),
            m_remoteVoxelProxies.end(),
            [&removedContentIds](const auto& proxy) {
                return removedContentIds.find(remoteEntityKey(proxy->id)) !=
                    removedContentIds.end();
            }),
        m_remoteVoxelProxies.end());

    m_remoteVoxelProxies.erase(
        std::remove_if(
            m_remoteVoxelProxies.begin(),
            m_remoteVoxelProxies.end(),
            [this, &snapshotsById](const auto& proxy) {
                const std::uint64_t key = remoteEntityKey(proxy->id);
                const auto snapshot = snapshotsById.find(key);
                if (snapshot == snapshotsById.end()) {
                    m_remoteVoxelProxyIndex.erase(key);
                    return true;
                }
                BenchmarkProfiler::instance().addCounter(
                    BenchmarkCounter::RemoteVoxelProxiesUpdated);
                if (proxy->cluster) {
                    proxy->cluster->transform().setPosition(
                        snapshot->second->position);
                    proxy->cluster->transform().setOrientation(
                        snapshot->second->orientation);
                    proxy->cluster->transform().setScale(
                        snapshot->second->scale);
                }
                return false;
            }),
        m_remoteVoxelProxies.end());

    const auto damageEvents =
        running.drainRemoteVoxelDamageEvents();
    if (remotePreviewActive) for (const auto& event : damageEvents) {
        queueCue(event.entity, CombatCueKind::Hull, glm::vec3(event.cell));
        if (cockpit && event.entity == actor->id)
            m_gamePlay.world().combatEffects().kick(0.2f);
    }
    const auto impacts = running.drainProjectileImpactEvents();
    constexpr std::size_t MaxImpactsPerFrame = 64;
    const std::size_t firstImpact = impacts.size() >
        MaxImpactsPerFrame
        ? impacts.size() - MaxImpactsPerFrame
        : 0;
    for (std::size_t index = firstImpact; index < impacts.size(); ++index) {
        const auto& impact = impacts[index];
        if (const auto gun = CombatEffectSettings::gun(impact.projectileKey))
            m_gamePlay.world().combatEffects().impact(*gun,impact.position,impact.normal,impact.scale);
    }

    const auto shieldHitEvents = running.drainShieldHitEvents();
    if (remotePreviewActive) for (const auto& event : shieldHitEvents)
        queueCue(event.entity, CombatCueKind::Shield, event.localImpactPosition);
    constexpr std::size_t MaxShieldHitFlashesPerFrame = 8;
    const std::size_t firstShieldHitEvent = shieldHitEvents.size() >
        MaxShieldHitFlashesPerFrame
        ? shieldHitEvents.size() - MaxShieldHitFlashesPerFrame
        : 0;
    for (std::size_t index = firstShieldHitEvent;
         index < shieldHitEvents.size(); ++index) {
        const auto& event = shieldHitEvents[index];
        m_gamePlay.world().combatEffects().shieldHit(
            event.entity,event.localImpactPosition,event.absorbedDamage);
        const auto localActor = m_gamePlay.world().entityId(m_gamePlay.world().player().ship());
        if (!m_gamePlay.freecamActive() &&
            ((remotePreviewActive && actor && event.entity == actor->id) ||
             (!remotePreviewActive && localActor && event.entity == *localActor)))
            m_gamePlay.world().combatEffects().kick(std::min(0.45f,event.absorbedDamage/100.0f) *
                m_gamePlay.world().combatEffects().settings.value(CombatEffectSettings::Global,CombatEffectSettings::ShieldKick));
    }

    const auto missionEvents =
        running.drainRemoteMissionStateEvents();
    if (!missionEvents.empty()) {
        const auto& event = missionEvents.back();
        const char* state = "STARTED";
        switch (event.state) {
        case voxellancer::protocol::MissionEventState::Failed:
            state = "FAILED";
            break;
        case voxellancer::protocol::MissionEventState::Succeeded:
            state = "SUCCEEDED";
            break;
        case voxellancer::protocol::MissionEventState::Started:
            break;
        }
        m_gamePlay.world().player().hud().showMessage(
            std::string("MISSION ") + state + ": " + event.missionKey);
    }

    const auto weaponEvents =
        running.drainRemoteWeaponFiredEvents();
    if (remotePreviewActive) {
        for (const auto& event : weaponEvents)
            queueCue(event.entity, CombatCueKind::Fire, glm::vec3(event.cell));
        m_gamePlay.soundManager().playCombatCues(combatCues);
    } else {
        m_gamePlay.soundManager().stopCombatCues();
    }
    constexpr std::size_t MaxWeaponMuzzleFlashesPerFrame = 32;
    const std::size_t firstEvent = weaponEvents.size() >
        MaxWeaponMuzzleFlashesPerFrame
        ? weaponEvents.size() - MaxWeaponMuzzleFlashesPerFrame
        : 0;
    for (std::size_t index = firstEvent; index < weaponEvents.size(); ++index) {
        const auto& event = weaponEvents[index];
        const auto snapshot = snapshotsById.find(remoteEntityKey(event.entity));
        if (snapshot == snapshotsById.end()) {
            continue;
        }

        const auto& state = *snapshot->second;
        const auto proxy = m_remoteVoxelProxyIndex.find(remoteEntityKey(event.entity));
        if (proxy == m_remoteVoxelProxyIndex.end() || !proxy->second->cluster) continue;
        const glm::vec3 firingPosition = state.position +
            state.orientation * ((glm::vec3(event.cell) -
                proxy->second->cluster->transform().center()) * state.scale);
        for (const auto& mount : proxy->second->equipmentStates) {
            if (mount.kind != voxellancer::protocol::EquipmentSlotKind::Weapon ||
                mount.cell != event.cell) continue;
            if (const auto gun = CombatEffectSettings::gun(mount.equipmentKey)) {
                const auto direction = state.orientation*glm::vec3(0,0,-1);
                const float offset = Property<float>(mount.equipmentKey+".general.bulletSpawnOffset",1).get();
                m_gamePlay.world().combatEffects().fire(*gun,firingPosition+direction*offset,
                    direction,state.scale,event.entity);
                if (cockpit && event.entity == actor->id)
                    m_gamePlay.world().combatEffects().kick(m_gamePlay.world().combatEffects().fireShake(*gun));
            }
        }
    }
}

void GamePlayScene::updateCombatEffects() {
    auto& world = m_gamePlay.world();
    auto& effects = world.combatEffects();
    auto& running = m_gamePlay.running();
    world.worldLogic().setShieldHitEventReplicationEnabled(!running.remotePreviewActive());
    std::vector<ShieldEffectBody> shields;
    std::unordered_set<std::uint64_t> active;
    const glm::vec3 viewer = m_gamePlay.cameraHead().position();
    const float distance = effects.settings.value(CombatEffectSettings::Global,
        CombatEffectSettings::ViewDistance);
    const auto addShield = [&](voxellancer::protocol::EntityId id, VoxelCluster& cluster,
                               std::uint64_t revision, ShieldType type, float fraction) {
        if (type == ShieldType::None || glm::distance(viewer,cluster.transform().position()) > distance)
            return;
        const auto index = remoteEntityKey(id);
        active.insert(index);
        auto& cache = m_shieldSurfaceCache[index];
        const auto sphere = cluster.bounds().minimalGridSphere();
        if (!cache.points || cache.cluster != &cluster || cache.voxelRevision != revision ||
            cache.voxelCount != cluster.voxelCount() || cache.type != type) {
            if (type == ShieldType::Sphere) {
                cache.points = CombatEffects::sphereSurface(sphere.position(),sphere.radius());
            } else {
                auto points = std::make_shared<std::vector<ShieldEffectPoint>>();
                constexpr glm::ivec3 neighbors[] = {{-1,0,0},{1,0,0},{0,-1,0},{0,1,0},{0,0,-1},{0,0,1}};
                for (const auto& entry : cluster.voxelMap())
                    for (const auto& neighbor : neighbors)
                        if (!cluster.voxel(entry.first+neighbor))
                            points->push_back({glm::vec3(entry.first)+glm::vec3(neighbor)*0.76f,
                                glm::vec3(neighbor),1});
                std::sort(points->begin(),points->end(),[](const auto& a, const auto& b) {
                    if (a.position.x != b.position.x) return a.position.x < b.position.x;
                    if (a.position.y != b.position.y) return a.position.y < b.position.y;
                    return a.position.z < b.position.z;
                });
                constexpr std::size_t MaxSurfacePoints = 2048;
                if (points->size() > MaxSurfacePoints) {
                    auto sampled = std::make_shared<std::vector<ShieldEffectPoint>>();
                    for (std::size_t i = 0; i < MaxSurfacePoints; ++i)
                        sampled->push_back((*points)[i*points->size()/MaxSurfacePoints]);
                    points = std::move(sampled);
                }
                cache.points = points;
            }
            cache.cluster = &cluster; cache.voxelRevision = revision;
            cache.voxelCount = cluster.voxelCount(); cache.type = type;
        }
        shields.push_back({id,cluster.transform(),type,fraction,sphere.position(),sphere.radius(),cache.points});
    };
    effects.beginProjectiles();
    if (running.remotePreviewActive()) {
        for (const auto& state : running.remoteReplicaSnapshots()) {
            const auto proxy = m_remoteVoxelProxyIndex.find(remoteEntityKey(state.id));
            if (proxy == m_remoteVoxelProxyIndex.end() || !proxy->second->cluster) continue;
            if (state.kind == voxellancer::protocol::EntitySnapshot::Kind::Ship)
                addShield(state.id,*proxy->second->cluster,proxy->second->geometryRevision,
                    proxy->second->shieldType,state.shieldFraction);
            if (state.kind == voxellancer::protocol::EntitySnapshot::Kind::Bullet)
                if (const auto gun = CombatEffectSettings::gun(proxy->second->definitionKey))
                    effects.projectile(state.id,*gun,state.position,state.directionalVelocity);
        }
    } else {
        for (auto* object : world.worldObjects()) {
            const auto id = world.entityId(object);
            if (!id) continue;
            if (object->objectType() == WorldObjectType::Bullet)
                if (const auto gun = CombatEffectSettings::gun(object->info().definitionKey()))
                    effects.projectile(*id,*gun,object->position(),object->physics().speed().directional());
        }
        for (auto* ship : world.ships()) {
            float hp = 0, maximum = 0;
            for (const auto& slot : ship->components().shieldSlots()) {
                if (slot->shield()) {
                    maximum += slot->shield()->maxHP();
                    if (!slot->shield()->depleted()) hp += slot->shield()->hp();
                }
            }
            if (const auto id = world.entityId(ship))
                addShield(*id,*ship,ship->voxelRevision(),ship->shieldType(),maximum > 0 ? hp/maximum : 0);
        }
    }
    effects.endProjectiles();
    effects.shields(shields);
    effects.build(viewer);
    for (auto it = m_shieldSurfaceCache.begin(); it != m_shieldSurfaceCache.end();) {
        if (!active.count(it->first)) it = m_shieldSurfaceCache.erase(it);
        else ++it;
    }
}

void GamePlayScene::drawEffectPreview() const {
    if (!(m_virtualOpen && m_tuning->effectsVisible())) return;
    GLint viewport[4], scissor[4];
    glGetIntegerv(GL_VIEWPORT,viewport);
    glGetIntegerv(GL_SCISSOR_BOX,scissor);
    const bool scissorEnabled = glIsEnabled(GL_SCISSOR_TEST);
    const int x = viewport[0]+static_cast<int>(viewport[2]*0.64f);
    const int y = viewport[1]+static_cast<int>(viewport[3]*0.31f);
    const int w = static_cast<int>(viewport[2]*0.28f);
    const int h = static_cast<int>(viewport[3]*0.36f);
    if (w <= 0 || h <= 0) return;
    glViewport(x,y,w,h);
    glEnable(GL_SCISSOR_TEST);
    glScissor(x,y,w,h);
    GLboolean depthMask;
    glGetBooleanv(GL_DEPTH_WRITEMASK,&depthMask);
    glDepthMask(GL_TRUE);
    glClear(GL_DEPTH_BUFFER_BIT);
    glDepthMask(depthMask);
    const auto view = glm::lookAt(glm::vec3(10,8,18),glm::vec3(0),glm::vec3(0,1,0));
    const auto projection = glm::perspective(glm::radians(45.0f),static_cast<float>(w)/h,0.1f,100.0f);
    m_effectRenderer->draw(m_gamePlay.world().combatEffects().preview(
        m_tuning->effectGroup(),m_effectPreviewTime),projection*view);
    glViewport(viewport[0],viewport[1],viewport[2],viewport[3]);
    glScissor(scissor[0],scissor[1],scissor[2],scissor[3]);
    if (!scissorEnabled) glDisable(GL_SCISSOR_TEST);
}

std::optional<voxellancer::protocol::EntityId> GamePlayScene::remoteLeadTarget() const {
    const auto& actor = m_gamePlay.running().remotePreviewSnapshot();
    if (!actor || !m_remoteLeadCue || m_remoteLeadCue->actor != actor->id ||
        m_gamePlay.freecamActive() || !Property<bool>("vfx.drawhud")) {
        return std::nullopt;
    }
    auto& player = m_gamePlay.world().player();
    // Both the cue and the crosshair are tested as viewing directions.
    const glm::vec3 origin = player.cameraHead().position();
    const glm::vec3 cue = m_remoteLeadCue->point - origin;
    const glm::vec3 crosshair = player.hud().crosshairPosition() - origin;
    const float alignment = glm::dot(cue, crosshair);
    constexpr float cosTolerance = 0.9997f; // About 1.4 degrees.
    if (alignment > 0 && alignment * alignment >=
        cosTolerance * cosTolerance * glm::dot(cue, cue) * glm::dot(crosshair, crosshair)) {
        return m_remoteLeadCue->target;
    }
    return std::nullopt;
}

std::optional<CrosshairAim> GamePlayScene::remoteAimPoint(
    const glm::vec3& origin, const glm::vec3& direction) const {
    const auto actor = m_gamePlay.running().remotePreviewSnapshot();
    if (!actor) return std::nullopt;
    const auto& contents = m_gamePlay.running().remoteEntityContents();
    const auto content = std::find_if(contents.begin(), contents.end(),
        [&actor](const auto& entry) { return entry.id == actor->id; });
    if (content == contents.end()) return std::nullopt;

    float range = std::numeric_limits<float>::infinity();
    for (const auto& slot : content->equipment) {
        if (slot.kind != voxellancer::protocol::EquipmentSlotKind::Weapon ||
            Property<std::string>::get(slot.equipmentKey + ".general.type") != "gun") continue;
        const std::string bullet = Property<std::string>(slot.equipmentKey + ".general.bullet");
        const float travel = Property<float>(bullet + ".general.speed").get() *
            Property<float>(bullet + ".general.lifetime").get();
        const auto profile = WeaponProfile::load(bullet);
        range = std::min(range, std::min(travel, profile.range));
    }
    if (!std::isfinite(range)) range = Property<float>("general.infinityAimDistance");
    const Ray ray(origin, direction);
    float nearest = range;
    float aimDistance = range;
    for (const auto& snapshot : m_gamePlay.running().remoteReplicaSnapshots()) {
        if (snapshot.id == actor->id) continue;
        const auto proxy = m_remoteVoxelProxyIndex.find(remoteEntityKey(snapshot.id));
        if (proxy == m_remoteVoxelProxyIndex.end() || !proxy->second->cluster) continue;
        auto& cluster = *proxy->second->cluster;
        if (!ray.intersects(cluster.bounds().sphere(cluster.transform()))) continue;
        const auto& transform = cluster.transform();
        for (const auto& entry : cluster.voxelMap()) {
            const auto hit = voxelRayInterval(origin, direction, transform.position(),
                transform.orientation(), transform.scale(), transform.center(), entry.first, range);
            if (hit && hit->x < nearest) {
                nearest = hit->x;
                aimDistance = (hit->x + hit->y) * 0.5f;
            }
        }
    }
    return CrosshairAim{origin + direction * aimDistance, nearest < range};
}

void GamePlayScene::drawRemoteContacts(const Camera& camera) const {
    m_remoteLeadCue.reset();
    if (!Property<bool>("vfx.drawhud")) {
        return;
    }
    const auto actor = m_gamePlay.running().remotePreviewSnapshot();
    if (!actor) {
        drawLocalCombatContacts(camera);
        return;
    }
    auto* font = UiFont::instance();
    const glm::vec4 color(1.0f, 0.32f, 0.22f, 1.0f);
    const bool showLead = !m_gamePlay.freecamActive();
    struct GunCue {
        glm::vec3 muzzle;
        glm::vec3 direction;
        float fieldOfAim;
        float speed;
        float lifetime;
        float range;
        float spawnOffset;
        bool inheritsVelocity;
    };
    std::vector<GunCue> guns;
    if (showLead) {
        const auto& contents = m_gamePlay.running().remoteEntityContents();
        const auto content = std::find_if(contents.begin(), contents.end(),
            [&actor](const auto& entry) { return entry.id == actor->id; });
        const auto proxy = m_remoteVoxelProxyIndex.find(remoteEntityKey(actor->id));
        if (content != contents.end() && proxy != m_remoteVoxelProxyIndex.end() &&
            proxy->second->cluster) {
            const glm::vec3 center = proxy->second->cluster->transform().center();
            for (const auto& slot : content->equipment) {
                if (slot.kind != voxellancer::protocol::EquipmentSlotKind::Weapon ||
                    Property<std::string>::get(slot.equipmentKey + ".general.type") != "gun") {
                    continue;
                }
                const std::string bullet = Property<std::string>(slot.equipmentKey + ".general.bullet");
                const float speed = Property<float>(bullet + ".general.speed");
                const float lifetime = Property<float>(bullet + ".general.lifetime");
                const auto profile = WeaponProfile::load(bullet);
                auto& offsets = proxy->second->projectileOffsets;
                auto offset = offsets.find(bullet);
                if (offset == offsets.end()) {
                    VoxelCluster projectile(1.0f);
                    const std::string file = Property<std::string>(bullet + ".general.voxelcluster");
                    ClusterCache::instance()->fillCluster(&projectile, "data/voxelcluster/" + file);
                    const float scale = Property<float>(bullet + ".general.scale", 1.0f);
                    const float length = projectile.bounds().minimalGridAABB().extent(ZAxis) * scale;
                    offset = offsets.emplace(bullet, length / 2.0f + glm::root_two<float>() * scale).first;
                }
                const std::string group = content->definitionKey + ".hardpointGroup" +
                    std::to_string(slot.group) + ".";
                guns.push_back({
                    actor->position + actor->orientation * ((glm::vec3(slot.cell) - center) * actor->scale),
                    actor->orientation * glm::normalize(Property<glm::vec3>(group + "direction").get()),
                    Property<float>(group + "fieldOfAim"),
                    speed, lifetime, profile.range,
                    offset->second + actor->scale, true});
            }
        }
    }
    float nearestLead = std::numeric_limits<float>::infinity();
    glm::vec2 cueScreen(0.0f);
    auto& player = m_gamePlay.world().player();
    const glm::vec3 origin = player.cameraHead().position();
    const glm::vec3 crosshairRay = glm::normalize(player.hud().crosshairPosition() - origin);
    const auto& contents = m_gamePlay.running().remoteEntityContents();
    using SlotKind = voxellancer::protocol::EquipmentSlotKind;
    const bool combat = combatHud();
    CombatHudFrame hudFrame;
    for (const auto& contact : m_gamePlay.running().remoteReplicaSnapshots()) {
        if (!contact.hostile || contact.id == actor->id ||
            contact.kind != voxellancer::protocol::EntitySnapshot::Kind::Ship) {
            continue;
        }
        const auto marker = projectContactMarker(
            camera.viewProjection() * glm::vec4(contact.position, 1.0f));
        if (!combat && marker.onScreen) {
            font->drawScreen("(", marker.position + glm::vec2(-0.02f, -0.014f),
                0.028f, color, FontAlign::CENTER);
            font->drawScreen(")", marker.position + glm::vec2(0.02f, -0.014f),
                0.028f, color, FontAlign::CENTER);
        } else if (!combat) {
            font->drawScreen("!", marker.position - glm::vec2(0.0f, 0.018f),
                0.028f, color, FontAlign::CENTER);
        }
        const auto distance = std::lround(glm::distance(actor->position, contact.position));
        const auto content = std::find_if(contents.begin(), contents.end(),
            [&contact](const auto& entry) { return entry.id == contact.id; });
        const auto proxy = m_remoteVoxelProxyIndex.find(remoteEntityKey(contact.id));
        const auto root = content != contents.end() ? content->definitionKey + ".general." : std::string();
        const auto name = root.empty() ? std::string("ENEMY") :
            Property<std::string>::get(root + "contactName", "ENEMY");
        if (combat) {
            hudFrame.contacts.push_back({contact.id, name, glm::distance(actor->position, contact.position),
                marker.position, marker.onScreen, contact.hullFraction, contact.shieldFraction});
            if (!m_selectedTarget || *m_selectedTarget != contact.id) continue;
        } else {
            const std::string label = name + (marker.behind ? " BEHIND - " : " - ") +
                std::to_string(distance) + " U";
            font->drawScreen(label,
                glm::vec2(glm::clamp(marker.position.x, 0.15f, 0.85f),
                    marker.position.y + 0.02f),
                0.017f, color, FontAlign::CENTER, 0.28f);
        }

        // The module legend appears only in fights, not while flying freely.
        if (showLead && marker.onScreen && distance < 450 && !root.empty() &&
            proxy != m_remoteVoxelProxyIndex.end() && proxy->second->cluster) {
            const bool hasShield = std::any_of(content->equipment.begin(), content->equipment.end(),
                [](const auto& slot) { return slot.kind == SlotKind::Shield && !slot.equipmentKey.empty(); });
            if (hasShield) {
                const glm::vec4 moduleColor(1.0f,0.82f,0.38f,1.0f);
                for (const auto& slot : content->equipment) {
                    if (slot.kind != SlotKind::Weapon || slot.equipmentKey.empty()) continue;
                    const auto point = contact.position + contact.orientation *
                        ((glm::vec3(slot.cell) - proxy->second->cluster->transform().center()) * contact.scale);
                    const auto module = projectContactMarker(camera.viewProjection() * glm::vec4(point, 1));
                    if (!module.onScreen) continue;
                    font->drawScreen("o", module.position - glm::vec2(0,0.009f),
                        0.018f, moduleColor, FontAlign::CENTER);
                }
                font->drawScreen("o: GUN",
                    marker.position + glm::vec2(0,0.04f), 0.013f, moduleColor, FontAlign::CENTER);
            }
        }

        if (content == contents.end() || proxy == m_remoteVoxelProxyIndex.end() ||
            !proxy->second->cluster) continue;
        VoxelAimSelection selection(proxy->second->cluster->transform().center());
        for (const auto& voxel : content->voxels) selection.consider(voxel.cell);
        if (!selection.cell()) continue;
        const glm::vec3 targetPoint = contact.position + contact.orientation *
            ((glm::vec3(*selection.cell()) - proxy->second->cluster->transform().center()) * contact.scale);
        std::optional<glm::vec3> point;
        for (const auto& gun : guns) {
            point = HardpointAimHelper::interceptPoint(gun.muzzle,
                targetPoint, contact.directionalVelocity -
                    (gun.inheritsVelocity ? actor->directionalVelocity : glm::vec3(0.0f)),
                gun.speed, gun.lifetime, gun.range, gun.spawnOffset);
            if (point && glm::dot(glm::normalize(*point - gun.muzzle), gun.direction) >=
                std::cos(gun.fieldOfAim)) break;
            point.reset();
        }
        if (!point) continue;
        const auto lead = projectContactMarker(camera.viewProjection() * glm::vec4(*point, 1.0f));
        if (!lead.onScreen) continue;
        const glm::vec3 direction = glm::normalize(*point - origin);
        const float leadDistance = 1.0f - glm::dot(direction, crosshairRay);
        if (leadDistance < nearestLead) {
            nearestLead = leadDistance;
            cueScreen = lead.position;
            m_remoteLeadCue = RemoteLeadCue{actor->id, contact.id, *point};
        }
    }
    if (m_remoteLeadCue) {
        const bool linedUp = remoteLeadTarget().has_value();
        const glm::vec2 safeCue = CombatHud::clearOfOwnShip(cueScreen);
        font->drawScreen(linedUp ? "(+)" : "+", safeCue - glm::vec2(0.0f, 0.012f),
            0.024f, glm::vec4(0.56f, 0.95f, 1.0f, 1.0f), FontAlign::CENTER);
    }
    if (combat && !m_gamePlay.freecamActive()) {
        std::sort(hudFrame.contacts.begin(), hudFrame.contacts.end(),
            [](const auto& a, const auto& b) { return a.distance < b.distance; });
        hudFrame.selected = m_selectedTarget;
        hudFrame.own = combatHudShip(*actor, true);
        const auto selected = std::find_if(m_gamePlay.running().remoteReplicaSnapshots().begin(),
            m_gamePlay.running().remoteReplicaSnapshots().end(),
            [this](const auto& entry) { return m_selectedTarget && entry.id == *m_selectedTarget; });
        if (selected != m_gamePlay.running().remoteReplicaSnapshots().end()) {
            hudFrame.target = combatHudShip(*selected, false);
        }
        m_combatHud->draw(hudFrame);
    }
}

void GamePlayScene::drawLocalCombatContacts(const Camera& camera) const {
    if (!combatHud() || m_gamePlay.freecamActive()) return;
    auto* ownShip = m_gamePlay.world().player().ship();
    if (!ownShip) return;

    std::vector<voxellancer::protocol::EntityVoxelState> ownVoxels, targetVoxels;
    const auto makeShip = [](Ship& ship, bool own,
        std::vector<voxellancer::protocol::EntityVoxelState>& voxels) {
        CombatHudShip result;
        result.definitionKey = ship.info().definitionKey();
        result.title = own ? "" : ship.info().name();
        float hull = 0, maximumHull = 0, shield = 0, maximumShield = 0;
        for (const auto& entry : ship.voxelMap()) {
            hull += entry.second->hp();
            maximumHull += entry.second->maxHP();
            voxels.push_back({entry.first, entry.second->visuals().color(),
                entry.second->density(), entry.second->hp(), entry.second->maxHP()});
        }
        for (const auto& slot : ship.components().shieldSlots()) {
            if (const auto value = slot->shield()) {
                shield += value->hp();
                maximumShield += value->maxHP();
            }
        }
        result.voxels = &voxels;
        result.hull = maximumHull > 0 ? glm::clamp(hull / maximumHull, 0.0f, 1.0f) : 0;
        result.shield = maximumShield > 0 ? glm::clamp(shield / maximumShield, 0.0f, 1.0f) : 0;
        const float capacity = ship.components().weaponEnergyCapacity();
        result.hasEnergy = own && capacity > 0;
        result.energy = capacity > 0 ? glm::clamp(ship.components().weaponEnergy() / capacity, 0.0f, 1.0f) : 0;
        if (own) {
            result.rocketRounds = static_cast<unsigned>(ship.components().rocketBay().total());
            const auto& bay = ship.components().rocketBay();
            result.rocketReady = bay.ready() || bay.cooldownLength() <= 0 ? 1.0f :
                glm::clamp(1.0f - bay.cooldownLeft() / bay.cooldownLength(), 0.0f, 1.0f);
        }
        return result;
    };

    CombatHudFrame frame;
    frame.own = makeShip(*ownShip, true, ownVoxels);
    frame.selected = m_selectedTarget;
    Ship* selected = nullptr;
    for (auto* ship : m_gamePlay.world().ships()) {
        if (ship == ownShip) continue;
        const auto relation = m_gamePlay.world().factionMatrix().getRelationToPlayer(
            ship->character()->faction()).type();
        if (relation != FactionRelationType::Enemy) continue;
        const auto id = m_gamePlay.world().entityId(ship);
        if (!id) continue;
        const auto marker = projectContactMarker(camera.viewProjection() * glm::vec4(ship->position(), 1.0f));
        frame.contacts.push_back({*id, ship->info().name(),
            glm::distance(ownShip->position(), ship->position()), marker.position, marker.onScreen,
            1.0f, 0.0f});
        if (m_selectedTarget && *m_selectedTarget == *id) selected = ship;
    }
    std::sort(frame.contacts.begin(), frame.contacts.end(),
        [](const auto& a, const auto& b) { return a.distance < b.distance; });
    if (selected) frame.target = makeShip(*selected, false, targetVoxels);
    for (auto& contact : frame.contacts) {
        if (auto* ship = dynamic_cast<Ship*>(m_gamePlay.world().worldObject(contact.id))) {
            float hull = 0, maximumHull = 0, shield = 0, maximumShield = 0;
            for (const auto& entry : ship->voxelMap()) {
                hull += entry.second->hp();
                maximumHull += entry.second->maxHP();
            }
            for (const auto& slot : ship->components().shieldSlots()) {
                if (const auto value = slot->shield()) {
                    shield += value->hp();
                    maximumShield += value->maxHP();
                }
            }
            contact.hull = maximumHull > 0 ? hull / maximumHull : 0;
            contact.shield = maximumShield > 0 ? shield / maximumShield : 0;
        }
    }
    if (const auto& lead = m_gamePlay.world().player().hud().leadPoint()) {
        const auto marker = projectContactMarker(camera.viewProjection() * glm::vec4(*lead, 1.0f));
        if (marker.onScreen) {
            const glm::vec2 position = CombatHud::clearOfOwnShip(marker.position);
            UiFont::instance()->drawScreen("+", position - glm::vec2(0.0f, 0.012f),
                0.022f, glm::vec4(0.56f, 0.95f, 1.0f, 1.0f), FontAlign::CENTER);
        }
    }
    m_combatHud->draw(frame);
}

bool GamePlayScene::conquestCombat() const {
    const auto* conquest = m_gamePlay.conquest();
    return conquest && conquest->mode() == conquest::ConquestSession::Mode::Combat;
}

bool GamePlayScene::combatHud() const {
    if (conquestCombat() || m_gamePlay.weaponRange() != nullptr) return true;
    // Other conquest modes (map, planning) keep their own menus.
    return !m_gamePlay.conquest();
}

CombatHudShip GamePlayScene::combatHudShip(
    const voxellancer::protocol::EntitySnapshot& snapshot, bool own) const {
    CombatHudShip ship;
    ship.hull = snapshot.hullFraction;
    ship.shield = snapshot.shieldFraction;
    ship.energy = snapshot.energyFraction;
    ship.hasEnergy = own;
    ship.rocketRounds = own ? snapshot.rocketRounds : 0;
    ship.rocketReady = snapshot.rocketReady;
    const auto& contents = m_gamePlay.running().remoteEntityContents();
    const auto content = std::find_if(contents.begin(), contents.end(),
        [&snapshot](const auto& entry) { return entry.id == snapshot.id; });
    if (content != contents.end()) {
        ship.definitionKey = content->definitionKey;
        ship.voxels = &content->voxels;
        if (!own) ship.title = Property<std::string>::get(content->definitionKey + ".general.contactName", "ENEMY");
    }
    return ship;
}

std::vector<TargetCandidate> GamePlayScene::combatTargetCandidates() const {
    std::vector<TargetCandidate> candidates;
    const auto actor = m_gamePlay.running().remotePreviewSnapshot();
    if (!actor) {
        auto* ownShip = m_gamePlay.world().player().ship();
        if (!ownShip) return candidates;
        const glm::vec3 origin = m_gamePlay.world().player().cameraHead().position();
        const glm::vec3 crosshair = glm::normalize(m_gamePlay.world().player().hud().crosshairPosition() - origin);
        for (auto* ship : m_gamePlay.world().ships()) {
            if (ship == ownShip) continue;
            const auto relation = m_gamePlay.world().factionMatrix().getRelationToPlayer(
                ship->character()->faction()).type();
            const auto id = m_gamePlay.world().entityId(ship);
            if (relation != FactionRelationType::Enemy || !id) continue;
            const glm::vec3 offset = ship->position() - origin;
            const float distance = glm::length(offset);
            candidates.push_back({*id, glm::distance(ownShip->position(), ship->position()),
                distance > 1e-4f ? glm::dot(offset / distance, crosshair) : 1.0f});
        }
        return candidates;
    }
    auto& player = m_gamePlay.world().player();
    const glm::vec3 origin = player.cameraHead().position();
    const glm::vec3 crosshair = glm::normalize(player.hud().crosshairPosition() - origin);
    for (const auto& contact : m_gamePlay.running().remoteReplicaSnapshots()) {
        if (!contact.hostile || contact.id == actor->id ||
            contact.kind != voxellancer::protocol::EntitySnapshot::Kind::Ship) continue;
        const glm::vec3 offset = contact.position - origin;
        const float distance = glm::length(offset);
        candidates.push_back({contact.id, glm::distance(actor->position, contact.position),
            distance > 1e-4f ? glm::dot(offset / distance, crosshair) : 1.0f});
    }
    return candidates;
}

void GamePlayScene::updateCombatTarget() {
    if (!combatHud()) {
        m_selectedTarget.reset();
        return;
    }
    const auto candidates = combatTargetCandidates();
    const bool present = m_selectedTarget && std::any_of(candidates.begin(), candidates.end(),
        [this](const auto& c) { return c.id == *m_selectedTarget; });
    // A destroyed target hands the selection to the next nearest enemy.
    if (!present) m_selectedTarget = cycleTarget(candidates, std::nullopt, 1);
    if (!m_gamePlay.running().remotePreviewSnapshot()) {
        auto* target = m_selectedTarget ? dynamic_cast<WorldObject*>(
            m_gamePlay.world().worldObject(*m_selectedTarget)) : nullptr;
        m_gamePlay.world().player().setTarget(target);
    }
}

bool GamePlayScene::combatKey(int key, int mods) {
    if (!combatHud() || m_gamePlay.conquestMapVisible() || m_gamePlay.freecamActive()) return false;
    switch (key) {
    case GLFW_KEY_TAB:
        m_selectedTarget = cycleTarget(combatTargetCandidates(), m_selectedTarget,
            mods & GLFW_MOD_SHIFT ? -1 : 1);
        if (!m_gamePlay.running().remotePreviewSnapshot())
            m_gamePlay.world().player().setTarget(m_selectedTarget
                ? m_gamePlay.world().worldObject(*m_selectedTarget) : nullptr);
        return true;
    case GLFW_KEY_T:
        m_selectedTarget = targetNearestCrosshair(combatTargetCandidates());
        if (!m_gamePlay.running().remotePreviewSnapshot())
            m_gamePlay.world().player().setTarget(m_selectedTarget
                ? m_gamePlay.world().worldObject(*m_selectedTarget) : nullptr);
        return true;
    case GLFW_KEY_L: m_combatHud->toggleList(); return true;
    case GLFW_KEY_V: m_combatHud->togglePanel(); return true;
    case GLFW_KEY_B: m_combatHud->toggleOwnShip(); return true;
    default: return false;
    }
}

void GamePlayScene::updateRemoteInfoOverlay() {
    // The combat HUD replaces the text overlay in Conquest fights and the gun range.
    if (combatHud()) {
        m_hudOverlay->setVisible(false);
        return;
    }
    m_hudOverlay->setPrimaryAction("", false, {});
    const auto& remoteSnapshot = m_gamePlay.running().remotePreviewSnapshot();
    if (!remoteSnapshot) {
        m_hudOverlay->setTextLines({});
        return;
    }

    std::vector<std::string> lines;
    std::ostringstream positionText;
    positionText << "SERVER X " << std::fixed << std::setprecision(1)
        << remoteSnapshot->position.x << " Y " << remoteSnapshot->position.y;
    lines.push_back(positionText.str());

    std::ostringstream statusText;
    statusText << "Z " << std::fixed << std::setprecision(1)
        << remoteSnapshot->position.z << " SHIELD " << std::setprecision(0)
        << remoteSnapshot->shieldFraction * 100.0f
        << "% HULL " << remoteSnapshot->hullFraction * 100.0f << "%";
    lines.push_back(statusText.str());

    if (glm::length(remoteSnapshot->engineState) > 0.01f) {
        std::ostringstream engineText;
        engineText << "ENGINE X " << std::fixed << std::setprecision(0)
            << remoteSnapshot->engineState.x * 100.0f
            << "% Y " << remoteSnapshot->engineState.y * 100.0f
            << "% Z " << remoteSnapshot->engineState.z * 100.0f
            << "%";
        lines.push_back(engineText.str());
    }

    const auto& remoteContents = m_gamePlay.running().remoteEntityContents();
    const auto actorContent = std::find_if(
        remoteContents.begin(),
        remoteContents.end(),
        [&remoteSnapshot](const auto& content) {
            return content.id == remoteSnapshot->id;
        });
    if (actorContent != remoteContents.end()) {
        constexpr std::size_t MaxEquipmentRows = 6;
        const std::size_t visibleRows = std::min(
            actorContent->equipment.size(), MaxEquipmentRows);
        for (std::size_t index = 0; index < visibleRows; ++index) {
            const auto& equipment = actorContent->equipment[index];
            const char* kind = "ITEM";
            switch (equipment.kind) {
            case voxellancer::protocol::EquipmentSlotKind::Engine:
                kind = "ENGINE";
                break;
            case voxellancer::protocol::EquipmentSlotKind::Weapon:
                kind = "WEAPON";
                break;
            case voxellancer::protocol::EquipmentSlotKind::Shield:
                kind = "SHIELD";
                break;
            case voxellancer::protocol::EquipmentSlotKind::ShieldGenerator:
                kind = "SHIELD GENERATOR";
                break;
            case voxellancer::protocol::EquipmentSlotKind::EnergyGenerator:
                kind = "ENERGY GENERATOR";
                break;
            }
            constexpr std::size_t MaxDisplayedKeyLength = 24;
            const std::string key = equipment.equipmentKey.substr(
                0, MaxDisplayedKeyLength);
            std::ostringstream equipmentText;
            equipmentText << kind << " " << equipment.group << " " << key;
            lines.push_back(equipmentText.str());
        }
        if (actorContent->equipment.size() > visibleRows) {
            std::ostringstream remainingText;
            remainingText << "EQUIPMENT +"
                << actorContent->equipment.size() - visibleRows
                << " MORE";
            lines.push_back(remainingText.str());
        }
    }

    m_hudOverlay->setTextLines(lines);
}

bool GamePlayScene::worldTreeRendererEnabled() const {
    return m_worldTreeRendererEnabled;
}

void GamePlayScene::setWorldTreeRendererEnabled(bool enabled) {
    m_worldTreeRendererEnabled = enabled;
    glow::debug()<< "Drawing Worldtree " << enabled;
}

HudOverlay& GamePlayScene::hudOverlay() {
    return *m_hudOverlay;
}

void GamePlayScene::setFps(float fps) {
    m_fps = fps;
}

void GamePlayScene::drawImpl(const Camera& camera) const {
    Camera visualCamera(camera.viewport().x,camera.viewport().y);
    visualCamera.setFovy(camera.fovy());
    visualCamera.setZNear(camera.zNear());
    visualCamera.setZFar(camera.zFar());
    visualCamera.setProjectionOffset(camera.projectionOffset());
    float kick = 0;
    if (!m_gamePlay.freecamActive() && !m_virtualOpen)
        kick = m_gamePlay.world().combatEffects().cameraKick();
    visualCamera.setEye(camera.eye()+camera.orientation()*glm::vec3(0,0.06f,0.18f)*kick);
    visualCamera.setOrientation(camera.orientation());
    {
        BenchmarkCpuScope cpuScope(BenchmarkMetric::SkyboxDraw);
        BenchmarkGpuScope gpuScope(BenchmarkMetric::SkyboxDraw);
        m_gamePlay.world().skybox().draw(visualCamera);
    }

    m_voxelRenderer->program()->setUniform("lightdir", m_defaultLightDir.get());

    {
        BenchmarkCpuScope cpuScope(BenchmarkMetric::WorldObjectDraw);
        BenchmarkGpuScope gpuScope(BenchmarkMetric::WorldObjectDraw);
        if (m_gamePlay.conquestMapVisible())
            m_voxelRenderer->setLighting(conquest::ConquestMapView::lighting(*m_gamePlay.conquest()));
        m_voxelRenderer->prepareDraw(visualCamera);
        UiFont::instance()->setCamera(camera);
        if (!m_gamePlay.running().remotePreviewActive()) {
            for (WorldObject* worldObject : m_gamePlay.world().worldObjects()) {
                if (worldObject->objectType() == WorldObjectType::Bullet &&
                    CombatEffectSettings::gun(worldObject->info().definitionKey())) continue;
                glm::vec3 offset(0);
                if (const auto id = m_gamePlay.world().entityId(worldObject))
                    offset = m_gamePlay.world().combatEffects().recoil(*id);
                VoxelRenderer::instance()->draw(*worldObject,offset);
            }
        }
        for (const auto& proxy : m_remoteVoxelProxies) {
            if (CombatEffectSettings::gun(proxy->definitionKey)) continue;
            if (proxy->cluster && proxy->cluster->voxelCount() > 0) {
                VoxelRenderer::instance()->draw(*proxy->cluster,
                    m_gamePlay.world().combatEffects().recoil(proxy->id));
            }
        }
    }
    m_voxelRenderer->afterDraw();

    m_effectRenderer->draw(m_gamePlay.world().combatEffects().boxes(),visualCamera.viewProjection());
    {
        BenchmarkCpuScope cpuScope(BenchmarkMetric::HudDraw);
        BenchmarkGpuScope gpuScope(BenchmarkMetric::HudDraw);
        const bool waitingForRemoteWorld = m_gamePlay.waitingForRemoteWorld();
        constexpr float overlayDistance = 8.0f;
        std::ostringstream fpsText;
        const GLboolean depthTestEnabled = glIsEnabled(GL_DEPTH_TEST);
        glDisable(GL_DEPTH_TEST);
        if (!waitingForRemoteWorld) {
            if (!m_gamePlay.aiDuel() && !m_virtualOpen &&
                !m_gamePlay.conquestMapVisible())
            {
                // Mirrors drawRemoteContacts, which hands contacts to the combat HUD under the same conditions.
                const bool combatMarkers = combatHud() && Property<bool>("vfx.drawhud") &&
                    m_gamePlay.world().player().ship() != nullptr;
                m_gamePlay.world().player().hud().setCombatMarkers(combatMarkers);
                m_gamePlay.world().player().hud().draw();
            }
            fpsText << "FPS: " << std::fixed << std::setprecision(1) << m_fps;
        }
        glDisable(GL_DEPTH_TEST);
        if (!waitingForRemoteWorld) {
            UiFont::instance()->drawScreen(
                fpsText.str(), glm::vec2(0.025f, 0.025f), 0.0225f);
        }
        if (!waitingForRemoteWorld) {
            drawRemoteContacts(visualCamera);
        } else {
            m_remoteLeadCue.reset();
        }
        m_hudOverlay->drawBackground();
        m_hudOverlay->drawText(camera);
        if (m_virtualOpen) m_virtualMap->draw(*m_virtualBase);
        else if (m_gamePlay.conquestMapVisible()) m_conquestMap->draw(*m_gamePlay.conquest());
#ifndef __EMSCRIPTEN__
        if (const auto* client = m_gamePlay.conquestClient()) {
            const glm::vec4 gold(1.0f, 0.85f, 0.4f, 1.0f);
            if (client->inLobby()) {
                UiFont::instance()->drawScreen("CONQUEST LOBBY", {0.5f, 0.30f}, 0.04f, gold, FontAlign::CENTER, 0.9f);
                UiFont::instance()->drawScreen(std::to_string(client->readyPlayers()) + " OF " +
                        std::to_string(client->players()) + " PILOT(S) READY",
                    {0.5f, 0.42f}, 0.025f, glm::vec4(1), FontAlign::CENTER, 0.9f);
                UiFont::instance()->drawScreen(client->isReady()
                        ? "YOU ARE READY. THE GAME STARTS WHEN EVERYBODY IS / ENTER CANCEL / ESC MENU"
                        : "ENTER READY UP / ESC MENU",
                    {0.5f, 0.52f}, 0.02f, client->isReady() ? gold : glm::vec4(1), FontAlign::CENTER, 0.9f);
            } else if (client->ready()) {
                // Corner icon: stays while the world is paused, and flashes for a few seconds when it resumes.
                const bool paused = client->halted() || client->allDocked();
                const auto now = std::chrono::steady_clock::now();
                if (paused != m_worldPaused) {
                    m_worldPaused = paused;
                    m_worldChanged = now;
                }
                if (client->joinOffers()) {
                    const auto offers = client->joinOffers();
                    std::string text = "JOIN THE FIGHT:";
                    if (offers & 1) text += "  7 TAKE A WINGMAN";
                    if (offers & 2) text += "  8 WATCH";
                    if (offers & 4) text += "  9 JOIN WITH YOUR FLEET";
                    else text += "  (FLEET JOIN NEEDS YOU TO BE CLOSER)";
                    UiFont::instance()->drawScreen(text, {0.5f, 0.92f}, 0.02f, gold, FontAlign::CENTER, 0.9f);
                }
                const bool recent = std::chrono::duration<float>(now - m_worldChanged).count() < 3.0f;
                if (paused)
                    UiFont::instance()->drawScreen(client->halted() ? "|| WORLD WAITS: ANOTHER PILOT IS IN COMBAT"
                                                                    : "|| WORLD PAUSED: ALL PILOTS DOCKED",
                        {0.98f, 0.04f}, 0.018f, gold, FontAlign::RIGHT, 0.9f);
                else if (recent)
                    UiFont::instance()->drawScreen("> WORLD RUNNING", {0.98f, 0.04f}, 0.018f,
                        glm::vec4(0.5f, 1.0f, 0.6f, 1.0f), FontAlign::RIGHT, 0.9f);
            }
        }
#endif
        if (const auto* range = m_gamePlay.weaponRange(); range && !m_virtualOpen) {
            UiFont::instance()->drawScreen(
                "WEAPON RANGE / 0 RESET / F3 VIRTUAL BASE",
                {0.5f, 0.08f}, 0.017f, glm::vec4(1), FontAlign::CENTER, 0.9f);
            if (range->showSelection()) {
                UiFont::instance()->drawScreen(
                    range->selectedName(), {0.5f, 0.13f}, 0.025f,
                    glm::vec4(0.25f, 0.85f, 0.95f, 1), FontAlign::CENTER, 0.8f);
            }
        }
        if (const auto* comparison = m_gamePlay.aiDuel()) {
            const glm::vec4 cyan(0.25f,0.85f,0.95f,1);
            const auto& watched = comparison->duel();
            for (int side = 0; side < 2; ++side) {
                const auto* ship = watched.ships[side].get();
                if (!ship) continue;
                const auto marker = projectContactMarker(
                    visualCamera.viewProjection()*glm::vec4(ship->position(),1));
                const glm::vec4 color = side == 0 ? glm::vec4(1,0.65f,0.25f,1) : cyan;
                UiFont::instance()->drawScreen(marker.onScreen ? "+" : "!",
                    marker.position,0.025f,color,FontAlign::CENTER);
                UiFont::instance()->drawScreen(
                    std::string(side == 0 ? "A " : "B ")+
                    AiDuelScenario::behaviourName(watched.behaviours[side])+
                    (marker.behind ? " BEHIND" : "")+" / "+
                    std::to_string(std::lround(glm::distance(camera.eye(),ship->position())))+" U",
                    {glm::clamp(marker.position.x,0.16f,0.84f),marker.position.y+0.03f},
                    0.015f,color,FontAlign::CENTER,0.30f);
            }
            UiFont::instance()->drawScreen("AI LAB / DUEL "+std::to_string(comparison->index()+1)+" OF "+
                std::to_string(AiDuelScenario::DuelCount),{0.025f,0.11f},0.020f,cyan,FontAlign::LEFT,0.47f);
            UiFont::instance()->drawScreen(std::string(AiDuelScenario::resultName(watched.result))+
                " / A "+std::to_string(std::lround(watched.hull[0]*100))+"% B "+
                std::to_string(std::lround(watched.hull[1]*100))+"% / "+
                std::to_string(static_cast<std::uint64_t>(
                    comparison->elapsedTicks()/SimulationTickRunner::TickRate))+" S",
                {0.025f,0.15f},0.015f,glm::vec4(1),FontAlign::LEFT,0.47f);
            UiFont::instance()->drawScreen(comparison->resolved() ?
                "FINISHED / TIMEOUTS ARE NOT WINS" : "120 S LIMIT / MATCHED HULLS AND GUNS",
                {0.025f,0.19f},0.014f,cyan,FontAlign::LEFT,0.47f);
            UiFont::instance()->drawScreen("1-9 / 0 DUEL 1-10 / COMMA PERIOD ALL / F CAMERA",
                {0.025f,0.23f},0.013f,glm::vec4(1),FontAlign::LEFT,0.47f);
            UiFont::instance()->drawScreen(
                std::string(AiDuelScenario::experimentName(watched.experiment))+
                " / LEAD - TRACK - ACCURACY",
                {0.56f,0.11f},0.016f,cyan,FontAlign::LEFT,0.41f);
            for (int side = 0; side < 2; ++side) {
                const auto& skill = watched.skills[side];
                const auto& fire = watched.fire[side];
                const std::string label = std::string(side == 0 ? "A " : "B ")+
                    AiDuelScenario::behaviourName(watched.behaviours[side]);
                const auto percent = [](float value) { return std::to_string(std::lround(value*100)); };
                UiFont::instance()->drawScreen(label+" / "+
                    percent(skill.lead)+" - "+percent(skill.tracking)+" - "+percent(skill.accuracy)+"%",
                    {0.56f,0.15f+side*0.075f},0.015f,glm::vec4(1),FontAlign::LEFT,0.41f);
                UiFont::instance()->drawScreen("SHOTS "+std::to_string(fire.shots)+" / HITS "+
                    std::to_string(fire.hits)+" / "+(fire.shots ?
                        std::to_string(std::lround(double(fire.hits)*100/fire.shots))+"%" : "NO SHOTS"),
                    {0.56f,0.18f+side*0.075f},0.014f,glm::vec4(1),FontAlign::LEFT,0.41f);
            }
        }
        if (waitingForRemoteWorld) {
            const glm::vec3 waitingPosition = camera.eye() +
                camera.orientation() * glm::vec3(0.0f, 0.0f, -overlayDistance);
            const auto lobby = m_gamePlay.running().remoteLobbyStatus();
            const char* waitingText =
                lobby && !lobby->worldStarted
                    ? "WAITING FOR PLAYERS"
                    : "CONNECTING";
            UiFont::instance()->drawString(
                waitingText,
                waitingPosition,
                camera.orientation(),
                FontSize::SIZE5x7,
                0.06f,
                FontAlign::CENTER
            );
        }
        if (depthTestEnabled) {
            glEnable(GL_DEPTH_TEST);
        }
    }

    // The station screens are opaque and drawn before the world's particles and overlays, which would show through.
    const auto* docking = m_gamePlay.conquest();
    const bool stationCovers = m_virtualOpen ||
        (m_gamePlay.conquestMapVisible() && docking && docking->mode() == conquest::ConquestSession::Mode::Docked);
    if (stationCovers) return;

    {
        BenchmarkCpuScope cpuScope(BenchmarkMetric::ParticleDraw);
        BenchmarkGpuScope gpuScope(BenchmarkMetric::ParticleDraw);
        m_gamePlay.world().particleEngine().draw(visualCamera);
    }

    if (m_worldTreeRendererEnabled) {
        BenchmarkCpuScope cpuScope(BenchmarkMetric::WorldTreeDraw);
        BenchmarkGpuScope gpuScope(BenchmarkMetric::WorldTreeDraw);
        m_worldTreeRenderer->draw(visualCamera);
    }
    drawEffectPreview();
}
