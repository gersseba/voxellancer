#include "gameplayscene.h"
#include "scenarios/aicomparisonscenario.h"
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
#include "gamestate/gameplay/gameplay.h"
#include "gamestate/game.h"
#include "gamestate/gameplay/input/gameplayfreecaminput.h"
#ifndef VOXELLANCER_HEADLESS_SERVER
#include "gamestate/gameplay/running/gameplayrunning.h"
#endif

#include "geometry/viewport.h"
#include "geometry/sphere.h"
#include "geometry/ray.h"
#include "geometry/voxelray.h"

#include "resource/clustercache.h"
#include "sound/soundmanager.h"

#include "ui/hud/hud.h"
#ifndef VOXELLANCER_HEADLESS_SERVER
#include "campaign/conquest/conquestclient.h"
#include "campaign/conquest/conquestsession.h"
#include "campaign/conquest/ui/conquestmap.h"
#include "ui/hud/combatcontacts.h"
#include "ui/hud/combathud.h"
#include "ui/hud/combattargets.h"
#include "ui/hud/hudoverlay.h"
#include "ui/contactmarker.h"
#include "ui/developerconsole.h"
#include "ui/uipainter.h"
#include "voxeleffect/combateffects.h"
#include "voxeleffect/combateffectrenderer.h"
#include "equipment/weapons/bullet.h"
#include "worldobject/worldobjectinfo.h"
#include "physics/physics.h"
#include "world/worldlogic.h"
#include "utils/safenormalize.h"
#endif
#include "ui/uifont.h"
#include "ui/voxelfontconstants.h"

#include "voxel/voxelrenderer.h"
#include "voxel/voxelclusterbounds.h"
#include "voxeleffect/voxelparticleengine.h"
#include "voxeleffect/voxelparticlesetup.h"
#ifndef VOXELLANCER_HEADLESS_SERVER
#include "voxel/voxel.h"
#include "voxel/voxelcluster.h"
#include "voxeleffect/voxelexplosiongenerator.h"
#endif

#include "world/world.h"
#include "worldobject/ship.h"
#include "worldobject/worldobject.h"
#include "worldobject/worldobjectcomponents.h"

#include "player.h"

#ifndef VOXELLANCER_HEADLESS_SERVER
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
#endif

GamePlayScene::GamePlayScene(GamePlay& gamePlay):
    m_gamePlay(gamePlay),
    m_voxelRenderer(VoxelRenderer::instance()),
    m_starField(std::make_shared<Starfield>()),
    m_worldTreeRendererEnabled(false),
    m_worldTreeRenderer(new WorldTreeRenderer()),
    m_defaultLightDir("vfx.lightdir"),
    m_fps(0.0f)
#ifndef VOXELLANCER_HEADLESS_SERVER
    , m_hudOverlay(new HudOverlay())
    , m_combatHud(new CombatHud())
#endif
{
#ifndef VOXELLANCER_HEADLESS_SERVER
    m_hudOverlay->setMinimized(true);
    m_hudOverlay->setVisible(true);
    m_hudOverlay->setFocusChangedCallback(
        [this]() { m_gamePlay.refreshMouseCursorMode(); });
    m_effectRenderer = std::make_unique<CombatEffectRenderer>();
    m_conquestMap = std::make_unique<conquest::ConquestMap>([this] { m_gamePlay.launchConquestCombat(); });
    m_developerConsole = std::make_unique<DeveloperConsole>(m_gamePlay.game()->settings(), World::instance()->combatEffects());
#endif
    addRenderPass(m_starField, 0);
}

GamePlayScene::~GamePlayScene() = default;

void GamePlayScene::update(float deltaSec) {
    m_starField->update(deltaSec, m_gamePlay.cameraHead().position());
#ifndef VOXELLANCER_HEADLESS_SERVER
    m_effectPreviewTime += deltaSec;
    updateRemoteVoxelProxies();
    updateRemoteInfoOverlay();
    const bool servicesWereVisible = m_developerConsole->developerVisible();
    if (m_gamePlay.running().localScenarioActive() && m_developerConsole->developerVisible()) {
        m_developerConsole->updateDeveloper(World::instance()->player().ship());
    } else if (m_developerConsole->developerVisible()) {
        m_developerConsole->setDeveloper(false);
    }
    if (m_developerConsole->developerVisible()) {
        m_hudOverlay->setVisible(false);
        m_gamePlay.setMouseCursorFree(true);
    } else if (servicesWereVisible) {
        m_gamePlay.setMouseCursorFree(false);
    }
    updateCombatTarget();
    World::instance()->player().hud().setStatusLabels(!combatHud());
    const bool conquestMap = m_gamePlay.conquestMapVisible();
    if (conquestMap) m_gamePlay.setMouseCursorFree(true);
    else if (m_conquestMapShown) m_gamePlay.setMouseCursorFree(false);
    m_conquestMapShown = conquestMap;
    updateCombatEffects();
#endif
}

void GamePlayScene::applyDeveloperConfiguration() {
#ifndef VOXELLANCER_HEADLESS_SERVER
    if (!m_gamePlay.running().remotePreviewActive())
        m_developerConsole->refreshDeveloper(*World::instance());
#endif
}

#ifndef VOXELLANCER_HEADLESS_SERVER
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
    if (m_gamePlay.conquestMapVisible()) return m_conquestMap->key(key, *m_gamePlay.conquest());
    if (key == GLFW_KEY_F2) {
        const bool opening = !m_developerConsole->developerVisible();
        if (opening && !m_gamePlay.running().localScenarioActive())
            m_gamePlay.startLocalScenario(WeaponRangeScenario::ScenarioId);
        if (opening && m_gamePlay.freecamActive()) m_gamePlay.setFreecamActive(false);
        m_developerConsole->setDeveloper(opening);
        if (opening) m_developerConsole->updateDeveloper(World::instance()->player().ship());
        m_gamePlay.setMouseCursorFree(opening);
        return true;
    }
    if (m_gamePlay.running().localScenarioActive() && !m_developerConsole->developerVisible()) return false;
    const bool captured = m_developerConsole->key(key);
    if (captured) m_gamePlay.setMouseCursorFree(m_developerConsole->developerVisible());
    return captured;
}

void GamePlayScene::stationScroll(double offset) {
    if (m_gamePlay.conquestMapVisible()) m_conquestMap->scroll(offset, *m_gamePlay.conquest());
}

bool GamePlayScene::stationMouse(int button, int action, glm::vec2 pointer) {
    if (m_gamePlay.conquestMapVisible())
        return m_conquestMap->mouse(button, action, pointer, *m_gamePlay.conquest());
    if (m_gamePlay.running().localScenarioActive() && !m_developerConsole->developerVisible()) return false;
    const bool captured = m_developerConsole->mouse(button, action, pointer);
    if (captured) m_gamePlay.setMouseCursorFree(m_developerConsole->developerVisible());
    return captured;
}

bool GamePlayScene::closeEquipment() {
    const bool closed = m_developerConsole->closeEquipment();
    if (closed) m_gamePlay.setMouseCursorFree(m_developerConsole->developerVisible());
    return closed;
}

bool GamePlayScene::developerConsoleVisible() const {
    return m_developerConsole->developerVisible();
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
        World::instance()->player().cameraHead().position();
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
            World::instance()->combatEffects().kick(0.2f);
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
            World::instance()->combatEffects().impact(*gun,impact.position,impact.normal,impact.scale);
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
        World::instance()->combatEffects().shieldHit(
            event.entity,event.localImpactPosition,event.absorbedDamage);
        const auto localActor = World::instance()->entityId(World::instance()->player().ship());
        if (!m_gamePlay.freecamActive() &&
            ((remotePreviewActive && actor && event.entity == actor->id) ||
             (!remotePreviewActive && localActor && event.entity == *localActor)))
            World::instance()->combatEffects().kick(std::min(0.45f,event.absorbedDamage/100.0f));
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
        World::instance()->player().hud().showMessage(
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
                World::instance()->combatEffects().fire(*gun,firingPosition+direction*offset,
                    direction,state.scale,event.entity);
                if (cockpit && event.entity == actor->id &&
                    (*gun == 2 || *gun == 3 || *gun == 4 || *gun == 8))
                    World::instance()->combatEffects().kick(0.35f);
            }
        }
    }
}

void GamePlayScene::updateCombatEffects() {
    auto& world = *World::instance();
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
    if (!m_developerConsole->effectsVisible()) return;
    constexpr float aspect = 0.28f/0.36f;
    GLint viewport[4];
    glGetIntegerv(GL_VIEWPORT,viewport);
    if (viewport[2] <= 0 || viewport[3] <= 0) return;
    const auto view = glm::lookAt(glm::vec3(10,8,18),glm::vec3(0),glm::vec3(0,1,0));
    const auto projection = glm::perspective(glm::radians(45.0f),
        aspect*viewport[2]/viewport[3],0.1f,100.0f);
    UiPainter::viewport({0.64f,0.33f,0.28f,0.36f},[&]() {
        m_effectRenderer->draw(World::instance()->combatEffects().preview(
            m_developerConsole->effectGroup(),m_effectPreviewTime),projection*view);
    });
}

std::optional<voxellancer::protocol::EntityId> GamePlayScene::leadTarget() const {
    if (!m_leadCue || !m_combatContacts || m_leadCue->actor != m_combatContacts->own.snapshot.id ||
        m_gamePlay.freecamActive() || !Property<bool>("vfx.drawhud")) {
        return std::nullopt;
    }
    auto& player = World::instance()->player();
    // Both the cue and the crosshair are tested as viewing directions.
    const glm::vec3 origin = player.cameraHead().position();
    const glm::vec3 cue = m_leadCue->point - origin;
    const glm::vec3 crosshair = player.hud().crosshairPosition() - origin;
    const float alignment = glm::dot(cue, crosshair);
    constexpr float cosTolerance = 0.9997f; // About 1.4 degrees.
    if (alignment > 0 && alignment * alignment >=
        cosTolerance * cosTolerance * glm::dot(cue, cue) * glm::dot(crosshair, crosshair)) {
        return m_leadCue->target;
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

std::optional<CombatContacts> GamePlayScene::combatContacts() const {
    const auto& running = m_gamePlay.running();
    if (!running.remotePreviewActive()) return localCombatContacts(*World::instance());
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
                ? proxy->second->cluster->bounds().sphere().radius() : 0.0f};
    };
    CombatContacts contacts{contact(*actor), {}};
    for (const auto& snapshot : running.remoteReplicaSnapshots()) {
        if (snapshot.hostile && snapshot.id != actor->id &&
            snapshot.kind == voxellancer::protocol::EntitySnapshot::Kind::Ship) {
            contacts.hostiles.push_back(contact(snapshot));
        }
    }
    return contacts;
}

std::optional<CombatShipDetails> GamePlayScene::combatShipDetails(voxellancer::protocol::EntityId id) const {
    const auto& running = m_gamePlay.running();
    if (!running.remotePreviewActive()) return localCombatShipDetails(*World::instance(), id);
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

std::vector<CombatGun> GamePlayScene::combatGuns(const CombatContact& own,
    const CombatShipDetails& details) const {
    if (!m_gamePlay.running().remotePreviewActive()) {
        Ship* ship = World::instance()->player().ship();
        return ship ? localCombatGuns(*ship) : std::vector<CombatGun>();
    }
    std::vector<CombatGun> guns;
    auto& offsets = m_remoteVoxelProxyIndex.at(remoteEntityKey(own.snapshot.id))->projectileOffsets;
    for (const auto& slot : details.content->equipment) {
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
            details.cellPosition(own.snapshot, slot.cell),
            own.snapshot.orientation * glm::normalize(Property<glm::vec3>(group + "direction").get()),
            Property<float>(group + "fieldOfAim"),
            Property<float>(bullet + ".general.speed"),
            Property<float>(bullet + ".general.lifetime"),
            WeaponProfile::load(bullet).range,
            offset->second + own.snapshot.scale});
    }
    return guns;
}

void GamePlayScene::drawCombatContacts(const Camera& camera) const {
    m_leadCue.reset();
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
                std::max(glm::distance(camera.eye(), snapshot.position), 1.0f))});
        if (m_selectedTarget != snapshot.id) continue;

        targetDetails = combatShipDetails(snapshot.id);
        frame.target = combatHudShip(contact, targetDetails, false);
        if (!targetDetails) continue;
        if (marker.onScreen && frame.contacts.back().distance < 450) {
            drawTargetModules(camera, snapshot, *targetDetails, marker.position);
        }
        if (!ownDetails) continue;
        const auto point = combatLeadPoint(combatGuns(own, *ownDetails),
            own.snapshot, snapshot, *targetDetails);
        if (!point) continue;
        const auto lead = projectContactMarker(camera.viewProjection() * glm::vec4(*point, 1.0f));
        if (!lead.onScreen) continue;
        m_leadCue = LeadCue{own.snapshot.id, snapshot.id, *point};
        UiFont::instance()->drawScreen(leadTarget() ? "(+)" : "+",
            CombatHud::clearOfOwnShip(lead.position) - glm::vec2(0.0f, 0.012f),
            0.024f, glm::vec4(0.56f, 0.95f, 1.0f, 1.0f), FontAlign::CENTER);
    }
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
    const bool hasGenerators = std::any_of(equipment.begin(), equipment.end(),
        [](const auto& slot) { return slot.kind == SlotKind::ShieldGenerator ||
            slot.kind == SlotKind::EnergyGenerator; });
    const bool hasShield = std::any_of(equipment.begin(), equipment.end(),
        [](const auto& slot) { return slot.kind == SlotKind::Shield && !slot.equipmentKey.empty(); });
    if (!hasGenerators && !hasShield) return;
    auto* font = UiFont::instance();
    const glm::vec4 color(1.0f, 0.82f, 0.38f, 1.0f);
    for (const auto& slot : equipment) {
        const bool generator = slot.kind == SlotKind::ShieldGenerator;
        const bool energy = slot.kind == SlotKind::EnergyGenerator;
        if (!generator && !energy && (slot.kind != SlotKind::Weapon || slot.equipmentKey.empty())) continue;
        const auto module = projectContactMarker(
            camera.viewProjection() * glm::vec4(details.cellPosition(target, slot.cell), 1.0f));
        if (!module.onScreen) continue;
        font->drawScreen(generator ? "G" : energy ? "E" : "o", module.position - glm::vec2(0, 0.009f),
            0.018f, color, FontAlign::CENTER);
    }
    font->drawScreen(hasGenerators ? "G: SHIELD / E: ENERGY / o: GUN" : "GENERATORS OFFLINE / o: GUN",
        legend + glm::vec2(0, 0.04f), 0.013f, color, FontAlign::CENTER);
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
    if (details) ship.voxels = &details->content->voxels;
    if (!own) ship.title = combatContactName(contact.definitionKey);
    return ship;
}

std::vector<TargetCandidate> GamePlayScene::combatTargetCandidates() const {
    std::vector<TargetCandidate> candidates;
    if (!m_combatContacts) return candidates;
    auto& player = World::instance()->player();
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
    auto& world = *World::instance();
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
        World::instance()->player().hud().crosshairScreen(), m_hudAspect);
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
#endif

bool GamePlayScene::worldTreeRendererEnabled() const {
    return m_worldTreeRendererEnabled;
}

void GamePlayScene::setWorldTreeRendererEnabled(bool enabled) {
    m_worldTreeRendererEnabled = enabled;
    glow::debug()<< "Drawing Worldtree " << enabled;
}

#ifndef VOXELLANCER_HEADLESS_SERVER
HudOverlay& GamePlayScene::hudOverlay() {
    return *m_hudOverlay;
}
#endif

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
#ifndef VOXELLANCER_HEADLESS_SERVER
    if (!m_gamePlay.freecamActive() && !m_developerConsole->developerVisible())
        kick = World::instance()->combatEffects().cameraKick();
#endif
    visualCamera.setEye(camera.eye()+camera.orientation()*glm::vec3(0,0.06f,0.18f)*kick);
    visualCamera.setOrientation(camera.orientation());
    {
        BenchmarkCpuScope cpuScope(BenchmarkMetric::SkyboxDraw);
        BenchmarkGpuScope gpuScope(BenchmarkMetric::SkyboxDraw);
        World::instance()->skybox().draw(visualCamera);
    }

    m_voxelRenderer->program()->setUniform("lightdir", m_defaultLightDir.get());

    {
        BenchmarkCpuScope cpuScope(BenchmarkMetric::WorldObjectDraw);
        BenchmarkGpuScope gpuScope(BenchmarkMetric::WorldObjectDraw);
        m_voxelRenderer->prepareDraw(visualCamera);
        UiFont::instance()->setCamera(camera);
        if (!m_gamePlay.running().remotePreviewActive()) {
            for (WorldObject* worldObject : World::instance()->worldObjects()) {
                if (worldObject->objectType() == WorldObjectType::Bullet &&
                    CombatEffectSettings::gun(worldObject->info().definitionKey())) continue;
                glm::vec3 offset(0);
#ifndef VOXELLANCER_HEADLESS_SERVER
                if (const auto id = World::instance()->entityId(worldObject))
                    offset = World::instance()->combatEffects().recoil(*id);
#endif
                VoxelRenderer::instance()->draw(*worldObject,offset);
            }
        }
#ifndef VOXELLANCER_HEADLESS_SERVER
        for (const auto& proxy : m_remoteVoxelProxies) {
            if (CombatEffectSettings::gun(proxy->definitionKey)) continue;
            if (proxy->cluster && proxy->cluster->voxelCount() > 0) {
                VoxelRenderer::instance()->draw(*proxy->cluster,
                    World::instance()->combatEffects().recoil(proxy->id));
            }
        }
#endif
    }
    m_voxelRenderer->afterDraw();

#ifndef VOXELLANCER_HEADLESS_SERVER
    m_effectRenderer->draw(World::instance()->combatEffects().boxes(),visualCamera.viewProjection());
#endif
    {
        BenchmarkCpuScope cpuScope(BenchmarkMetric::HudDraw);
        BenchmarkGpuScope gpuScope(BenchmarkMetric::HudDraw);
#ifndef VOXELLANCER_HEADLESS_SERVER
        const bool waitingForRemoteWorld = m_gamePlay.waitingForRemoteWorld();
#else
        const bool waitingForRemoteWorld = false;
#endif
        constexpr float overlayDistance = 8.0f;
        std::ostringstream fpsText;
        const GLboolean depthTestEnabled = glIsEnabled(GL_DEPTH_TEST);
        glDisable(GL_DEPTH_TEST);
        if (!waitingForRemoteWorld) {
#ifndef VOXELLANCER_HEADLESS_SERVER
            if (!m_gamePlay.aiComparison() && !m_developerConsole->developerVisible() &&
                !m_gamePlay.conquestMapVisible())
#endif
            {
                World::instance()->player().hud().draw();
            }
            fpsText << "FPS: " << std::fixed << std::setprecision(1) << m_fps;
        }
        glDisable(GL_DEPTH_TEST);
        if (!waitingForRemoteWorld) {
            UiFont::instance()->drawScreen(
                fpsText.str(), glm::vec2(0.025f, 0.025f), 0.0225f);
        }
#ifndef VOXELLANCER_HEADLESS_SERVER
        if (!waitingForRemoteWorld) {
            drawCombatContacts(visualCamera);
        } else {
            m_leadCue.reset();
        }
        m_hudOverlay->drawBackground();
        m_hudOverlay->drawText(camera);
        m_developerConsole->draw();
        if (m_gamePlay.conquestMapVisible()) m_conquestMap->draw(*m_gamePlay.conquest());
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
        if (const auto* range = m_gamePlay.weaponRange(); range && !m_developerConsole->developerVisible()) {
            UiFont::instance()->drawScreen(
                "WEAPON RANGE / 1-8 SELECT / 0 RESET / F2 ARMORY",
                {0.5f, 0.08f}, 0.017f, glm::vec4(1), FontAlign::CENTER, 0.9f);
            if (range->showSelection()) {
                UiFont::instance()->drawScreen(
                    range->selectedName(), {0.5f, 0.13f}, 0.025f,
                    glm::vec4(0.25f, 0.85f, 0.95f, 1), FontAlign::CENTER, 0.8f);
            }
        }
        if (const auto* comparison = m_gamePlay.aiComparison()) {
            std::array<int,5> counts{};
            for (const auto& duel : comparison->duels())
                ++counts[static_cast<std::size_t>(duel.result)];
            const glm::vec4 cyan(0.25f,0.85f,0.95f,1);
            const auto& watched = comparison->duels()[comparison->watchedPair()];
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
                    AiComparisonScenario::behaviourName(watched.behaviours[side])+
                    (marker.behind ? " BEHIND" : "")+" / "+
                    std::to_string(std::lround(glm::distance(camera.eye(),ship->position())))+" U",
                    {glm::clamp(marker.position.x,0.16f,0.84f),marker.position.y+0.03f},
                    0.015f,color,FontAlign::CENTER,0.30f);
            }
            UiFont::instance()->drawScreen("AI LAB / 16 CONTROLLED PAIRS",
                {0.025f,0.11f},0.020f,cyan,FontAlign::LEFT,0.47f);
            UiFont::instance()->drawScreen("WINS  A "+std::to_string(counts[1])+
                " / B "+std::to_string(counts[2])+" / "+
                std::to_string(static_cast<std::uint64_t>(
                    comparison->elapsedTicks()/SimulationTickRunner::TickRate))+" S / VIEW "+
                std::to_string(comparison->watchedPair()+1),
                {0.025f,0.15f},0.015f,glm::vec4(1),FontAlign::LEFT,0.47f);
            for (std::size_t index = 0; index < comparison->duels().size(); ++index) {
                const auto& duel = comparison->duels()[index];
                const std::string row = std::to_string(index+1)+" "+
                    AiComparisonScenario::experimentName(duel.experiment)+" A "+
                    std::to_string(static_cast<int>(std::lround(duel.hull[0]*100)))+
                    "% B "+std::to_string(static_cast<int>(std::lround(duel.hull[1]*100)))+
                    "% / "+AiComparisonScenario::resultName(duel.result);
                UiFont::instance()->drawScreen(row,{0.025f,0.195f+float(index)*0.022f},
                    0.013f,index == comparison->watchedPair() ? cyan : glm::vec4(1),
                    FontAlign::LEFT,0.47f);
            }
            UiFont::instance()->drawScreen(comparison->finished() ?
                "FINISHED / TIMEOUTS ARE NOT WINS" : "120 S LIMIT / MATCHED HULLS AND GUNS",
                {0.025f,0.64f},0.014f,cyan,FontAlign::LEFT,0.47f);
            UiFont::instance()->drawScreen("1-9 / 0 FIRST 10 / COMMA PERIOD ALL / F CAMERA",
                {0.025f,0.68f},0.013f,glm::vec4(1),FontAlign::LEFT,0.47f);
            UiFont::instance()->drawScreen(
                std::string(AiComparisonScenario::experimentName(watched.experiment))+
                " / LEAD - TRACK - ACCURACY",
                {0.56f,0.11f},0.016f,cyan,FontAlign::LEFT,0.41f);
            for (int side = 0; side < 2; ++side) {
                const auto& skill = watched.skills[side];
                const auto& fire = watched.fire[side];
                const std::string label = std::string(side == 0 ? "A " : "B ")+
                    AiComparisonScenario::behaviourName(watched.behaviours[side]);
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
#endif
        if (depthTestEnabled) {
            glEnable(GL_DEPTH_TEST);
        }
    }

    {
        BenchmarkCpuScope cpuScope(BenchmarkMetric::ParticleDraw);
        BenchmarkGpuScope gpuScope(BenchmarkMetric::ParticleDraw);
        World::instance()->particleEngine().draw(visualCamera);
    }

    if (m_worldTreeRendererEnabled) {
        BenchmarkCpuScope cpuScope(BenchmarkMetric::WorldTreeDraw);
        BenchmarkGpuScope gpuScope(BenchmarkMetric::WorldTreeDraw);
        m_worldTreeRenderer->draw(visualCamera);
    }
#ifndef VOXELLANCER_HEADLESS_SERVER
    drawEffectPreview();
#endif
}
