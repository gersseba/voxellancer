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

#include "equipment/engine.h"
#include "equipment/engineslot.h"
#include "equipment/gear.h"
#include "equipment/shield.h"
#include "equipment/shieldslot.h"
#include "equipment/shieldtype.h"
#include "equipment/weaponcatalog.h"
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
#include "ui/hud/combatcontacts.h"
#include "campaign/conquest/ui/combatbackdrop.h"
#include "campaign/conquest/ui/conquestmapview.h"
#include "campaign/conquest/ui/mapcloudrenderer.h"
#include "campaign/conquest/ui/conqueststation.h"
#include "ui/hud/combathud.h"
#include "ui/hud/combattargets.h"
#include "ui/hud/hudoverlay.h"
#include "ui/contactmarker.h"
#include "ui/tuningmodel.h"
#include "ui/uipainter.h"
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
#include "voxeleffect/voxelparticleengine.h"
#include "voxeleffect/voxelparticlesetup.h"
#include "voxel/specialvoxels/engineslotvoxel.h"
#include "voxel/voxel.h"
#include "voxel/voxelcluster.h"
#include "voxeleffect/voxelexplosiongenerator.h"

#include "world/world.h"
#include "worldobject/ship.h"
#include "worldobject/worldobject.h"
#include "worldobject/worldobjectcomponents.h"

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
    std::uint8_t mk = 1;

    unsigned shieldMk() const {
        for (const auto& slot : equipmentStates)
            if (slot.kind == voxellancer::protocol::EquipmentSlotKind::Shield) return slot.mk;
        return 1;
    }
};

GamePlayScene::GamePlayScene(GamePlay& gamePlay):
    m_gamePlay(gamePlay),
    m_voxelRenderer(VoxelRenderer::instance()),
    m_starField(std::make_shared<Starfield>()),
    m_worldTreeRendererEnabled(false),
    m_worldTreeRenderer(new WorldTreeRenderer([this]() -> World& { return m_gamePlay.world(); })),
    m_defaultLightDir("vfx.lightdir"),
    m_fillLight("vfx.filllight", 0.6f),
    m_fps(0.0f)
    , m_hudOverlay(new HudOverlay())
    , m_combatHud(new CombatHud())
{
    m_hudOverlay->setMinimized(true);
    m_hudOverlay->setVisible(true);
    m_hudOverlay->setFocusChangedCallback(
        [this]() { m_gamePlay.refreshMouseCursorMode(); });
    m_effectRenderer = std::make_unique<CombatEffectRenderer>();
    m_cloudRenderer = std::make_unique<conquest::MapCloudRenderer>();
    m_backdrop = std::make_unique<conquest::CombatBackdrop>();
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
    m_backdrop->setEnvironment(m_gamePlay.combatEnvironment());
    m_backdrop->update(deltaSec);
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
            std::to_string(ship.thruster) + std::to_string(ship.launcher) + "." + std::to_string(ship.launcherMod);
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
        proxy.mk = content.mk;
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
                    direction,state.scale*gear::tierSize(mount.mk),event.entity);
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
                               std::uint64_t revision, ShieldType type, float fraction, unsigned mk) {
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
        shields.push_back({id,cluster.transform(),type,fraction,sphere.position(),sphere.radius(),cache.points,mk});
    };
    // Nozzles that point backwards and are free glow while the ship accelerates forward.
    const auto addExhaust = [&](VoxelCluster& cluster, glm::ivec3 cell, glm::vec3 engineState, const std::string& key,
                                unsigned mk) {
        if (mk < 2 || engineState.z >= 0 || !cluster.voxel(cell) || cluster.voxel(cell+glm::ivec3(0,0,1))) return;
        const auto color = Property<std::uint32_t>::get(key+".visuals.color");
        const auto& transform = cluster.transform();
        effects.exhaust(transform.applyTo(glm::vec3(cell)+glm::vec3(0,0,0.5f)),
            transform.orientation()*glm::vec3(0,0,1),-engineState.z,transform.scale(),
            glm::vec3((color>>16)&0xFF,(color>>8)&0xFF,color&0xFF)/255.0f,mk);
    };
    effects.beginProjectiles();
    if (running.remotePreviewActive()) {
        for (const auto& state : running.remoteReplicaSnapshots()) {
            const auto proxy = m_remoteVoxelProxyIndex.find(remoteEntityKey(state.id));
            if (proxy == m_remoteVoxelProxyIndex.end() || !proxy->second->cluster) continue;
            if (state.kind == voxellancer::protocol::EntitySnapshot::Kind::Ship)
                addShield(state.id,*proxy->second->cluster,proxy->second->geometryRevision,
                    proxy->second->shieldType,state.shieldFraction,proxy->second->shieldMk());
            if (state.kind == voxellancer::protocol::EntitySnapshot::Kind::Ship)
                for (const auto& slot : proxy->second->equipmentStates)
                    if (slot.kind == voxellancer::protocol::EquipmentSlotKind::Engine && !slot.equipmentKey.empty())
                        addExhaust(*proxy->second->cluster,slot.cell,state.engineState,slot.equipmentKey,slot.mk);
            if (state.kind == voxellancer::protocol::EntitySnapshot::Kind::Bullet)
                if (const auto gun = CombatEffectSettings::gun(proxy->second->definitionKey))
                    effects.projectile(state.id,*gun,state.position,state.directionalVelocity,proxy->second->mk);
        }
    } else {
        for (auto* object : world.worldObjects()) {
            const auto id = world.entityId(object);
            if (!id) continue;
            if (object->objectType() == WorldObjectType::Bullet)
                if (const auto gun = CombatEffectSettings::gun(object->info().definitionKey()))
                    effects.projectile(*id,*gun,object->position(),object->physics().speed().directional(),
                        static_cast<Projectile*>(object)->mk);
        }
        for (auto* ship : world.ships()) {
            float hp = 0, maximum = 0;
            unsigned mk = 1;
            for (const auto& slot : ship->components().engineSlots())
                if (slot->engine() && slot->voxel())
                    addExhaust(*ship,slot->voxel()->cell(),ship->components().engineState().directional(),
                        slot->engine()->equipmentKey(),slot->engine()->mk());
            for (const auto& slot : ship->components().shieldSlots()) {
                if (slot->shield()) {
                    mk = slot->shield()->mk();
                    maximum += slot->shield()->maxHP();
                    if (!slot->shield()->depleted()) hp += slot->shield()->hp();
                }
            }
            if (const auto id = world.entityId(ship))
                addShield(*id,*ship,ship->voxelRevision(),ship->shieldType(),maximum > 0 ? hp/maximum : 0,mk);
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
    constexpr float aspect = 0.28f/0.36f;
    GLint viewport[4];
    glGetIntegerv(GL_VIEWPORT,viewport);
    if (viewport[2] <= 0 || viewport[3] <= 0) return;
    const auto view = glm::lookAt(glm::vec3(10,8,18),glm::vec3(0),glm::vec3(0,1,0));
    const auto projection = glm::perspective(glm::radians(45.0f),
        aspect*viewport[2]/viewport[3],0.1f,100.0f);
    UiPainter::viewport({0.64f,0.33f,0.28f,0.36f},[&]() {
        m_effectRenderer->draw(m_gamePlay.world().combatEffects().preview(
            m_tuning->effectGroup(),m_effectPreviewTime),projection*view);
    });
}

GamePlayScene::ContactHull GamePlayScene::contactHull(voxellancer::protocol::EntityId id) const {
    if (!m_gamePlay.running().remotePreviewActive()) {
        const WorldObject* object = m_gamePlay.world().worldObject(id);
        return object ? ContactHull{object, object->voxelRevision()} : ContactHull{};
    }
    const auto proxy = m_remoteVoxelProxyIndex.find(remoteEntityKey(id));
    return proxy != m_remoteVoxelProxyIndex.end() && proxy->second->cluster
        ? ContactHull{proxy->second->cluster.get(), proxy->second->geometryRevision} : ContactHull{};
}

namespace {
    HullPose hullPose(const voxellancer::protocol::EntitySnapshot& ship, const VoxelCluster& hull) {
        return {ship.position, ship.orientation, ship.scale, hull.transform().center()};
    }
}

std::optional<LeadAim> GamePlayScene::leadAim() const {
    if (!m_combatContacts || m_gamePlay.freecamActive()) return std::nullopt;
    auto& player = m_gamePlay.world().player();
    const glm::vec3 origin = player.cameraHead().position();
    const glm::vec3 direction = glm::normalize(player.hud().crosshairPosition() - origin);
    const float margin = glm::radians(Property<float>("gameplay.aimMargin", 0.6f).get());
    const auto& own = m_combatContacts->own.snapshot;
    const auto& hostiles = m_combatContacts->hostiles;

    if (aimMode() == AimMode::Ghost) {
        if (!m_leadGhost || m_leadGhost->actor != own.id) return std::nullopt;
        const auto hull = contactHull(m_leadGhost->target);
        if (!hull.cluster) return std::nullopt;
        const auto pick = pickHullVoxel(*hull.cluster, m_leadGhost->pose, origin, direction, margin);
        if (!pick) return std::nullopt;
        return LeadAim{m_leadGhost->target, pick->cell, pick->exact};
    }

    std::optional<LeadAim> best;
    float nearest = 0; // Voxels right under the crosshair go before those within the margin.
    const voxellancer::protocol::EntitySnapshot* ship = nullptr;
    glm::vec3 offset(0);
    for (const auto& contact : hostiles) {
        const auto& snapshot = contact.snapshot;
        const auto hull = contactHull(snapshot.id);
        if (!hull.cluster) continue;
        // Skip ships that are nowhere near the line of sight.
        const glm::vec3 sight = snapshot.position - origin;
        const float depth = glm::dot(sight, direction);
        if (glm::length(sight - direction * depth) > contact.radius * 2 + std::abs(depth) * std::tan(margin)) continue;
        const auto pose = hullPose(snapshot, *hull.cluster);
        const auto pick = pickHullVoxel(*hull.cluster, pose, origin, direction,
            m_selectedTarget == snapshot.id ? margin : 0.0f);
        if (!pick) continue;
        const float distance = pick->exact ? pick->distance : std::numeric_limits<float>::max();
        if (best && nearest <= distance) continue;
        best = LeadAim{snapshot.id, pick->cell};
        nearest = distance;
        ship = &snapshot;
        offset = pose.offset(glm::vec3(pick->cell));
    }
    // Out of reach of every gun they fire straight ahead instead of not at all.
    if (best && !combatLead(combatGuns(m_combatContacts->own), own, *ship, offset)) return std::nullopt;
    return best;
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
        if (slot.kind != voxellancer::protocol::EquipmentSlotKind::Weapon) continue;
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
    voxellancer::protocol::EntityId object;
    for (const auto& snapshot : m_gamePlay.running().remoteReplicaSnapshots()) {
        if (snapshot.id == actor->id ||
            snapshot.kind == voxellancer::protocol::EntitySnapshot::Kind::Bullet) continue;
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
                object = snapshot.id;
                aimDistance = (hit->x + hit->y) * 0.5f;
            }
        }
    }
    return CrosshairAim{origin + direction * aimDistance, nearest < range, object};
}

std::optional<CombatContacts> GamePlayScene::combatContacts() const {
    const auto& running = m_gamePlay.running();
    if (!running.remotePreviewActive()) return localCombatContacts(m_gamePlay.world());
    const auto& actor = running.remotePreviewSnapshot();
    if (!actor) return std::nullopt;
    const auto contact = [this, &running](const voxellancer::protocol::EntitySnapshot& snapshot) {
        const auto& contents = running.remoteEntityContents();
        const auto content = std::find_if(contents.begin(), contents.end(),
            [&snapshot](const auto& entry) { return entry.id == snapshot.id; });
        const auto proxy = m_remoteVoxelProxyIndex.find(remoteEntityKey(snapshot.id));
        return CombatContact{snapshot,
            content != contents.end() ? content->definitionKey : std::string(),
            proxy != m_remoteVoxelProxyIndex.end() && proxy->second->cluster
                ? proxy->second->cluster->bounds().sphere().radius() : 0.0f,
            content != contents.end() ? content->pilotMarks : 0u};
    };
    CombatContacts contacts{contact(*actor), {}, {}};
    for (const auto& snapshot : running.remoteReplicaSnapshots()) {
        if (snapshot.id != actor->id &&
            snapshot.kind == voxellancer::protocol::EntitySnapshot::Kind::Ship) {
            (snapshot.hostile ? contacts.hostiles : contacts.allies).push_back(contact(snapshot));
        }
    }
    return contacts;
}

std::optional<CombatShipDetails> GamePlayScene::combatShipDetails(voxellancer::protocol::EntityId id) const {
    const auto& running = m_gamePlay.running();
    if (!running.remotePreviewActive()) return localCombatShipDetails(m_gamePlay.world(), id);
    const auto& contents = running.remoteEntityContents();
    const auto content = std::find_if(contents.begin(), contents.end(),
        [&id](const auto& entry) { return entry.id == id; });
    const auto proxy = m_remoteVoxelProxyIndex.find(remoteEntityKey(id));
    if (content == contents.end() || proxy == m_remoteVoxelProxyIndex.end() ||
        !proxy->second->cluster) return std::nullopt;
    // Not owned: the client keeps the content at least until the next update.
    return CombatShipDetails{{std::shared_ptr<void>(), &*content},
        proxy->second->cluster->transform().center()};
}

std::vector<CombatGun> GamePlayScene::combatGuns(const CombatContact& own) const {
    if (!m_gamePlay.running().remotePreviewActive()) {
        Ship* ship = m_gamePlay.world().player().ship();
        return ship ? localCombatGuns(*ship) : std::vector<CombatGun>();
    }
    std::vector<CombatGun> guns;
    const auto details = combatShipDetails(own.snapshot.id);
    if (!details) return guns;
    auto& offsets = m_remoteVoxelProxyIndex.at(remoteEntityKey(own.snapshot.id))->projectileOffsets;
    for (const auto& slot : details->content->equipment) {
        if (slot.kind != voxellancer::protocol::EquipmentSlotKind::Weapon ||
            slot.equipmentKey.empty()) continue;
        const std::string bullet = Property<std::string>(slot.equipmentKey + ".general.bullet");
        auto offset = offsets.find(bullet);
        if (offset == offsets.end()) {
            VoxelCluster projectile(1.0f);
            const std::string file = Property<std::string>(bullet + ".general.voxelcluster");
            ClusterCache::instance()->fillCluster(&projectile, "data/voxelcluster/" + file);
            const float scale = Property<float>(bullet + ".general.scale", 1.0f);
            const float length = projectile.bounds().minimalGridAABB().extent(ZAxis) * scale;
            offset = offsets.emplace(bullet, length / 2.0f + glm::root_two<float>() * scale).first;
        }
        const std::string group = own.definitionKey + ".hardpointGroup" + std::to_string(slot.group) + ".";
        guns.push_back({
            details->cellPosition(own.snapshot, slot.cell),
            own.snapshot.orientation * glm::normalize(Property<glm::vec3>(group + "direction").get()),
            Property<float>(group + "fieldOfAim"),
            Property<float>(bullet + ".general.speed"),
            Property<float>(bullet + ".general.lifetime"),
            WeaponProfile::load(bullet).range,
            offset->second + own.snapshot.scale});
    }
    return guns;
}

void GamePlayScene::drawLeadGhost(const Camera& camera, const CombatContact& target,
    CombatHudFrame& frame) const {
    const auto& own = m_combatContacts->own;
    const auto hull = contactHull(target.snapshot.id);
    if (!hull.cluster) return;
    const auto lead = combatLead(combatGuns(own), own.snapshot, target.snapshot, glm::vec3(0));
    if (!lead) return;
    HullPose pose = hullPose(target.snapshot, *hull.cluster);
    pose.position = lead->point;
    pose.orientation = HardpointAimHelper::rotationIn(target.snapshot.angularVelocity, lead->time) * pose.orientation;
    m_leadGhost = LeadGhost{own.snapshot.id, target.snapshot.id, pose};

    m_ghostOutline.update(*hull.cluster, hull.revision);
    const auto lines = m_ghostOutline.lines(pose, camera.eye());
    for (std::size_t i = 0; i + 1 < lines.size(); i += 2) {
        const glm::vec4 from = camera.viewProjection() * glm::vec4(lines[i], 1.0f);
        const glm::vec4 to = camera.viewProjection() * glm::vec4(lines[i + 1], 1.0f);
        if (from.w <= 0.01f || to.w <= 0.01f) continue;
        frame.ghost.push_back(glm::vec2(from) / from.w);
        frame.ghost.push_back(glm::vec2(to) / to.w);
    }
    // Recedes where it would only trace the ship itself.
    const float apart = glm::distance(pose.position, target.snapshot.position) / std::max(target.radius, 1.0f);
    frame.ghostOpacity = glm::mix(0.35f, 1.0f, glm::clamp(apart, 0.0f, 1.0f));
}

void GamePlayScene::drawCombatContacts(const Camera& camera) const {
    m_leadGhost.reset();
    m_hudContacts.clear();
    if (!Property<bool>("vfx.drawhud") || !combatHud() || !m_combatContacts ||
        m_gamePlay.freecamActive()) return;
    const CombatContact& own = m_combatContacts->own;
    const auto ownDetails = combatShipDetails(own.snapshot.id);
    std::optional<CombatShipDetails> targetDetails;

    CombatHudFrame frame;
    frame.selected = m_selectedTarget;
    frame.own = combatHudShip(own, ownDetails, true);
    for (const auto& contact : m_combatContacts->hostiles) {
        const auto& snapshot = contact.snapshot;
        const auto marker = projectContactMarker(
            camera.viewProjection() * glm::vec4(snapshot.position, 1.0f));
        frame.contacts.push_back({snapshot.id, combatContactName(contact.definitionKey),
            glm::distance(own.snapshot.position, snapshot.position), marker.position, marker.onScreen,
            snapshot.hullFraction, snapshot.shieldFraction,
            glm::min(0.25f, contact.radius * camera.projection()[1][1] * 0.5f /
                std::max(glm::distance(camera.eye(), snapshot.position), 1.0f)), contact.pilotMarks});
        if (m_selectedTarget != snapshot.id) continue;

        targetDetails = combatShipDetails(snapshot.id);
        frame.target = combatHudShip(contact, targetDetails, false);
        if (!targetDetails) continue;
        if (aimMode() == AimMode::Ghost) drawLeadGhost(camera, contact, frame);
        if (marker.onScreen && frame.contacts.back().distance < 450) {
            // Modules are marked where they have to be aimed at.
            auto aimed = snapshot;
            if (m_leadGhost) {
                aimed.position = m_leadGhost->pose.position;
                aimed.orientation = m_leadGhost->pose.orientation;
            }
            drawTargetModules(camera, aimed, *targetDetails, marker.position);
        }
    }
    for (const auto& contact : m_combatContacts->allies) {
        const auto marker = projectContactMarker(camera.viewProjection() * glm::vec4(contact.snapshot.position, 1.0f));
        const auto name = combatContactName(contact.definitionKey);
        frame.allies.push_back({name == "ENEMY" ? "WINGMAN" : name,
            glm::distance(own.snapshot.position, contact.snapshot.position), marker.position, marker.onScreen,
            contact.snapshot.hullFraction});
    }
    if (leadAim()) frame.aimed = m_gamePlay.world().player().hud().crosshairScreen();
    std::sort(frame.contacts.begin(), frame.contacts.end(),
        [](const auto& a, const auto& b) { return a.distance < b.distance; });
    m_combatHud->draw(frame);
    m_hudContacts = std::move(frame.contacts);
    m_hudAspect = camera.projection()[1][1] / camera.projection()[0][0];
}

void GamePlayScene::drawTargetModules(const Camera& camera,
    const voxellancer::protocol::EntitySnapshot& target, const CombatShipDetails& details,
    const glm::vec2& legend) const {
    using SlotKind = voxellancer::protocol::EquipmentSlotKind;
    const auto& equipment = details.content->equipment;
    const bool hasShield = std::any_of(equipment.begin(), equipment.end(),
        [](const auto& slot) { return slot.kind == SlotKind::Shield && !slot.equipmentKey.empty(); });
    if (!hasShield) return;
    auto* font = UiFont::instance();
    const glm::vec4 color(1.0f, 0.82f, 0.38f, 1.0f);
    for (const auto& slot : equipment) {
        if (slot.kind != SlotKind::Weapon || slot.equipmentKey.empty()) continue;
        const auto module = projectContactMarker(
            camera.viewProjection() * glm::vec4(details.cellPosition(target, slot.cell), 1.0f));
        if (!module.onScreen) continue;
        font->drawScreen("o", module.position - glm::vec2(0, 0.009f), 0.018f, color, FontAlign::CENTER);
    }
    font->drawScreen("o: GUN", legend + glm::vec2(0, 0.088f), 0.013f, color, FontAlign::CENTER);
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

CombatHudShip GamePlayScene::combatHudShip(const CombatContact& contact,
    const std::optional<CombatShipDetails>& details, bool own) const {
    CombatHudShip ship;
    ship.hull = contact.snapshot.hullFraction;
    ship.shield = contact.snapshot.shieldFraction;
    ship.energy = contact.snapshot.energyFraction;
    ship.hasEnergy = own && (!details || details->hasEnergy);
    ship.rocketRounds = own ? contact.snapshot.rocketRounds : 0;
    ship.rocketReady = contact.snapshot.rocketReady;
    ship.definitionKey = contact.definitionKey;
    if (details) {
        ship.voxels = &details->content->voxels;
        ship.emptyStations = details->content->emptyStations;
    }
    if (!own) ship.title = combatContactName(contact.definitionKey);
    ship.pilotMarks = own ? 0 : contact.pilotMarks;
    return ship;
}

std::vector<TargetCandidate> GamePlayScene::combatTargetCandidates() const {
    std::vector<TargetCandidate> candidates;
    if (!m_combatContacts) return candidates;
    auto& player = m_gamePlay.world().player();
    const glm::vec3 origin = player.cameraHead().position();
    const glm::vec3 crosshair = glm::normalize(player.hud().crosshairPosition() - origin);
    for (const auto& contact : m_combatContacts->hostiles) {
        const glm::vec3 offset = contact.snapshot.position - origin;
        const float distance = glm::length(offset);
        candidates.push_back({contact.snapshot.id,
            glm::distance(m_combatContacts->own.snapshot.position, contact.snapshot.position),
            distance > 1e-4f ? glm::dot(offset / distance, crosshair) : 1.0f});
    }
    return candidates;
}

void GamePlayScene::updateCombatTarget() {
    if (!combatHud()) {
        m_combatContacts.reset();
        m_selectedTarget.reset();
        return;
    }
    m_combatContacts = combatContacts();
    const auto candidates = combatTargetCandidates();
    const bool present = m_selectedTarget && std::any_of(candidates.begin(), candidates.end(),
        [this](const auto& c) { return c.id == *m_selectedTarget; });
    // A destroyed target hands the selection to the next nearest enemy.
    selectCombatTarget(present ? m_selectedTarget : cycleTarget(candidates, std::nullopt, 1));
}

void GamePlayScene::selectCombatTarget(std::optional<voxellancer::protocol::EntityId> target) {
    m_selectedTarget = target;
    // A locally simulated ship needs the target itself, e.g. for its rockets.
    auto& world = m_gamePlay.world();
    if (!m_gamePlay.running().remotePreviewActive() && world.player().ship())
        world.player().setTarget(target ? world.worldObject(*target) : nullptr);
}

bool GamePlayScene::targetingAvailable() const {
    return combatHud() && !m_gamePlay.conquestMapVisible() && !m_gamePlay.freecamActive();
}

void GamePlayScene::cycleCombatTarget(int step) {
    if (targetingAvailable()) selectCombatTarget(cycleTarget(combatTargetCandidates(), m_selectedTarget, step));
}

void GamePlayScene::targetAtCrosshair() {
    if (!targetingAvailable()) return;
    const auto target = CombatHud::contactAt(m_hudContacts,
        m_gamePlay.world().player().hud().crosshairScreen(), m_hudAspect);
    if (target) selectCombatTarget(target);
}

bool GamePlayScene::combatKey(int key, int mods) {
    if (!targetingAvailable()) return false;
    switch (key) {
    case GLFW_KEY_TAB:
        cycleCombatTarget(mods & GLFW_MOD_SHIFT ? -1 : 1);
        return true;
    case GLFW_KEY_T:
        selectCombatTarget(targetNearestCrosshair(combatTargetCandidates()));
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
    const auto* map = m_gamePlay.conquestMapVisible() ? m_gamePlay.conquestView() : nullptr;
    if (map) m_cloudRenderer->draw(map->storms().clouds(), visualCamera.viewProjection());

    m_voxelRenderer->program()->setUniform("lightdir", m_defaultLightDir.get());

    {
        BenchmarkCpuScope cpuScope(BenchmarkMetric::WorldObjectDraw);
        BenchmarkGpuScope gpuScope(BenchmarkMetric::WorldObjectDraw);
        if (m_backdrop->hasBodies()) {
            m_voxelRenderer->setLighting(m_backdrop->lighting());
            m_voxelRenderer->prepareDraw(visualCamera);
            m_backdrop->drawBodies(visualCamera);
            m_voxelRenderer->afterDraw();
        }
        if (m_gamePlay.conquestMapVisible())
            m_voxelRenderer->setLighting(conquest::ConquestMapView::lighting(*m_gamePlay.conquest()));
        else {
            VoxelLighting combat;
            combat.fill = m_fillLight.get();
            m_voxelRenderer->setLighting(combat);
        }
        m_voxelRenderer->prepareDraw(visualCamera);
        m_backdrop->drawDrift(visualCamera);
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

    m_backdrop->drawClouds(visualCamera);
    m_effectRenderer->draw(m_backdrop->bolts(), visualCamera.viewProjection());
    m_effectRenderer->draw(m_gamePlay.world().combatEffects().boxes(),visualCamera.viewProjection());
    if (map) m_effectRenderer->draw(map->storms().bolts(), visualCamera.viewProjection());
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
                m_gamePlay.world().player().hud().draw();
            }
            if (Property<bool>::get("vfx.showfps", false))
                fpsText << "FPS: " << std::fixed << std::setprecision(1) << m_fps;
        }
        glDisable(GL_DEPTH_TEST);
        if (!waitingForRemoteWorld) {
            UiFont::instance()->drawScreen(
                fpsText.str(), glm::vec2(0.025f, 0.025f), 0.0225f);
        }
        if (!waitingForRemoteWorld && m_gamePlay.shipLost())
            UiFont::instance()->drawScreen("YOUR SHIP IS LOST. YOUR WINGMEN FIGHT ON, YOU TAKE OVER THE NEXT SHIP THAT IS LEFT.",
                glm::vec2(0.5f, 0.12f), 0.02f, glm::vec4(1.0f, 0.72f, 0.3f, 1.0f), FontAlign::CENTER, 0.9f);
        if (!waitingForRemoteWorld) {
            drawCombatContacts(visualCamera);
        } else {
            m_leadGhost.reset();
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
