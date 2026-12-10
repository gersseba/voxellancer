#include "stationoutfitter.h"
#include "world/handler/splash.h"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <sstream>
#include <stdexcept>
#include <GL/glew.h>
#include <GLFW/glfw3.h>
#include <glow/Buffer.h>
#include <glow/Program.h>
#include <glow/Texture.h>
#include <glow/VertexArrayObject.h>
#include <glow/VertexAttributeBinding.h>
#include <glowutils/global.h>

#include "display/rendering/screenquad.h"
#include "display/rendering/shaderloader.h"
#include "equipment/weaponcatalog.h"
#include "equipment/rocketcatalog.h"
#include "equipment/shield.h"
#include "equipment/shieldcatalog.h"
#include "equipment/shieldslot.h"
#include "property/property.h"
#include "resource/ddstexture.h"
#include "resource/clustercache.h"
#include "resource/worldobjectbuilder.h"
#include "campaign/contracts/contractlevel.h"
#include "campaign/contracts/contractthreat.h"
#include "ui/uifont.h"
#include "campaign/contracts/ui/shippreview.h"
#include "utils/simulationtickrunner.h"
#include "equipment/hardpoint.h"
#include "equipment/weapon.h"
#include "player.h"
#include "resource/weaponbuilder.h"
#include "scenarios/weaponrangescenario.h"
#include "voxel/voxel.h"
#include "voxel/specialvoxels/hardpointvoxel.h"
#include "world/world.h"
#include "worldobject/ship.h"
#include "worldobject/worldobjectcomponents.h"
#include "voxeleffect/combateffects.h"
#include "settings/settingsstore.h"
#include <glow/logging.h>

using namespace voxellancer::protocol;
namespace {
    const glm::vec3 Accent(0.30f,0.83f,0.90f), Muted(0.48f,0.63f,0.71f);
    const glm::vec3 Panel(0.035f,0.065f,0.10f), Surface(0.055f,0.105f,0.15f);
    const glm::vec3 Missing(1.0f,0.22f,0.20f);
    bool contains(glm::vec4 r, glm::vec2 p) {
        return p.x >= r.x && p.x <= r.x+r.z && p.y >= r.y && p.y <= r.y+r.w;
    }
    std::string number(float value, int precision = 0) {
        std::ostringstream stream;
        stream << std::fixed << std::setprecision(precision) << value;
        return stream.str();
    }
    std::string resultText(ContractResult result) {
        switch (result) {
        case ContractResult::None: return "WELCOME ABOARD. PREPARE YOUR NEXT SORTIE.";
        case ContractResult::Accepted: return "SERVER CONFIRMED - READY WHEN YOU ARE";
        case ContractResult::InsufficientCredits: return "NOT ENOUGH CREDITS - COMPLETE A CONTRACT";
        case ContractResult::AlreadyOwned: return "OFFER SOLD OR EQUIPMENT ALREADY FITTED";
        case ContractResult::WrongPhase: return "ACTION UNAVAILABLE DURING THIS RUN PHASE";
        case ContractResult::Incompatible: return "THAT EQUIPMENT DOES NOT FIT THIS SHIP";
        case ContractResult::StaleRequest: return "SESSION CHANGED - PLEASE TRY AGAIN";
        case ContractResult::Unavailable: return "WEAPON OR PILOT NO LONGER AVAILABLE";
        case ContractResult::MissionCompleted: return "ATTACK COMPLETE - SURVIVORS MAY CHOOSE SALVAGE";
        case ContractResult::MissionAborted: return "CONTRACT ABORTED - NO REWARD";
        case ContractResult::InventoryFull: return "INVENTORY FULL - 64 STORED WEAPONS MAXIMUM";
        case ContractResult::InvalidSlot: return "MOUNT NO LONGER EXISTS - SELECT ANOTHER";
        case ContractResult::InvalidRoute: return "CHOOSE A CONNECTED DESTINATION";
        case ContractResult::HullIntact: return "STRUCTURE INTACT - NO MISSING VOXELS TO REBUILD";
        case ContractResult::RewardAlreadyClaimed: return "YOUR REWARD HAS ALREADY BEEN CLAIMED";
        case ContractResult::InvalidReward: return "THIS REWARD IS UNAVAILABLE - CHOOSE ANOTHER";
        case ContractResult::RunDefeated: return "ALL PILOTS LOST - RUN ENDED";
        case ContractResult::CheckpointFailed: return "COULD NOT SAVE CHECKPOINT - CHECK DISK AND TRY TRAVEL AGAIN";
        }
        return "UNKNOWN SERVER RESULT";
    }
}

StationOutfitter::StationOutfitter(SettingsStore& settings, CombatEffects& effects, Submit submit):
    m_submit(std::move(submit)), m_settings(settings), m_combatEffects(effects), m_quad(new ScreenQuad()) {
    m_combatEffects.settings.restore(settings);
    for (std::size_t i = 0; i < WeaponRangeScenario::GunCount; ++i) {
        const auto key = WeaponRangeScenario::gunKey(i);
        if (!settings.group("weapon_" + key).empty())
            m_tunings.try_emplace(key,key).first->second.restore(settings);
    }
    for (std::uint8_t i = 0; i < rockets::TypeCount; ++i) {
        if (settings.group(std::string("rocket_") + rockets::defaults(i).key).empty()) continue;
        m_rocketTunings.try_emplace(i,i).first->second.restore(settings);
    }
}
StationOutfitter::~StationOutfitter() = default;

void StationOutfitter::setDeveloper(bool enabled) {
    m_developer = enabled;
    if (!enabled) rockets::resetTuning();
    m_rockets = false;
    m_visible = enabled;
    m_equipment = enabled;
    m_tuning = enabled;
    m_effects = false;
    m_station = false;
    m_weapon = enabled ? 1 : 0;
    m_mount = -1;
    m_slider = -1;
    m_pending = 0;
}

void StationOutfitter::updateDeveloper(Ship* ship, float deltaSec) {
    if (ship) {
        // The practice ship carries one stack of the selected rocket (Dart before one is chosen), so R fires what is being tuned.
        auto& bay = ship->components().rocketBay();
        const auto wanted = static_cast<std::uint8_t>(m_rockets ? m_weapon - 1 : 0);
        if (!bay.installed() || bay.stacks().empty() || bay.stacks().front().type != wanted || bay.total() < 5) {
            bay = rockets::Bay(rockets::MaxTier, 1000);
            bay.add(wanted, 50);
        }
    }
    ContractStatus status;
    status.alive = ship != nullptr;
    EntityContentSnapshot content;
    if (ship) {
        for (const auto& entry : ship->voxelMap())
            content.voxels.push_back({entry.first});
        for (const auto& mount : ship->components().hardpoints()) {
            std::uint8_t id = 0;
            if (mount->weapon()) {
                for (std::size_t i = 0; i < WeaponRangeScenario::GunCount; ++i)
                    if (WeaponRangeScenario::gunKey(i) == mount->weapon()->equipmentKey())
                        id = static_cast<std::uint8_t>(i + 1);
            }
            status.mounts.push_back({mount->voxel()->cell(), id});
        }
    }
    const bool shown = m_visible;
    update(status, &content, deltaSec);
    m_visible = shown;
    m_equipment = true;
    if (m_mount < 0 && !status.mounts.empty()) m_mount = 0;
    layout();
}

WeaponTuning& StationOutfitter::tuning() {
    const auto key = WeaponRangeScenario::gunKey(m_weapon - 1);
    auto inserted = m_tunings.try_emplace(key,key);
    if (inserted.second) inserted.first->second.restore(m_settings);
    return inserted.first->second;
}

RocketTuning& StationOutfitter::rocketTuning() {
    const auto rocket = static_cast<std::uint8_t>(m_weapon - 1);
    auto inserted = m_rocketTunings.try_emplace(rocket,rocket);
    if (inserted.second) inserted.first->second.restore(m_settings);
    return inserted.first->second;
}

void StationOutfitter::refreshDeveloper(World& world) {
    for (const auto& entry : m_tunings) entry.second.refresh(world);
    for (const auto& entry : m_rocketTunings) entry.second.refresh();
}

void StationOutfitter::tuneSlider(int index, float x) {
    const auto layout = configurationLayout();
    configuration().slide(index,(x-layout.sliderLeft)/layout.sliderWidth);
    m_tuningField = index;
}

void StationOutfitter::configurationChanged() {
    m_saveAttempted = false;
    m_saveError.clear();
}

ConfigurationLayout StationOutfitter::configurationLayout() const {
    return m_effects ? ConfigurationLayout{0.29f,0.04f,0.34f,0.15f,0.515f,0.24f,0.09f,0.013f} :
        ConfigurationLayout{0.28f,0.042f,0.46f,0.29f,0.78f,0.35f,0.13f,0.014f};
}

ConfigurationMenu StationOutfitter::configuration() {
    if (m_effects) {
        const auto group = m_effectGroup;
        return {m_combatEffects.settings.fields(group),
            [this,group](std::size_t field) { return m_combatEffects.settings.value(group,field); },
            [this,group](std::size_t field,float value) {
                m_combatEffects.settings.set(group,field,value); configurationChanged();
            },
            [this,group]() { m_combatEffects.settings.reset(group); configurationChanged(); },
            [this,group]() { m_combatEffects.settings.persist(m_settings,group); }};
    }
    if (m_rockets) {
        auto& rocket = rocketTuning();
        return {rocket.fields(),
            [&rocket](std::size_t field) { return rocket.value(field); },
            [this,&rocket](std::size_t field,float value) {
                rocket.set(field,value); rocket.refresh(); configurationChanged();
            },
            [this,&rocket]() { rocket.reset(); configurationChanged(); },
            [this,&rocket]() { rocket.persist(m_settings); }};
    }
    auto& gun = tuning();
    return {gun.fields(),
        [&gun](std::size_t field) { return gun.value(field); },
        [this,&gun](std::size_t field,float value) {
            gun.set(field,value); gun.refresh(*World::instance()); configurationChanged();
        },
        [this,&gun]() { gun.reset(); gun.refresh(*World::instance()); configurationChanged(); },
        [this,&gun]() { gun.persist(m_settings); }};
}

void StationOutfitter::update(const std::optional<ContractStatus>& state,
    const EntityContentSnapshot* ship, float deltaSec) {
    const bool station = state && state->phase != ContractPhase::Mission;
    if (station != m_station || (state && state->phase != m_status.phase) ||
        (state && state->currentNode != m_status.currentNode) ||
        (state && state->run != m_status.run) ||
        (state && state->alive != m_status.alive)) {
        m_visible = station;
        m_equipment = false;
        m_defense = false;
        m_market = false;
        m_bar = false;
        m_mount = -1;
        m_pending = 0;
        m_sendFailed = false;
        m_map = state && (state->phase != ContractPhase::Station || !state->alive);
        m_rewardSelection = 0;
    }
    m_station = station;
    if (!state) { m_status = ContractStatus{}; return; }
    m_status = *state;
    int width, height;
    glfwGetWindowSize(glfwGetCurrentContext(), &width, &height);
    if (width > 0 && height > 0) m_aspect = static_cast<float>(width) / height;
    if (m_pending) {
        m_pendingTime += deltaSec;
        if (state->acknowledgedSequence >= m_pending) {
            m_pending = 0;
            m_message = resultText(state->result);
        }
    } else if (!m_sendFailed) {
        m_message = resultText(state->result);
    }
    m_voxels = ship ? ship->voxels : std::vector<EntityVoxelState>{};
    m_missingCells.clear();
    if (ship && !m_developer && !ship->definitionKey.empty()) {
        if (m_hullDefinition != ship->definitionKey) {
            VoxelCluster hull(1);
            ClusterCache::instance()->fillCluster(&hull,
                WorldObjectBuilder::clusterPath(ship->definitionKey));
            m_hullCells.clear();
            for (const auto& entry : hull.voxelMap()) m_hullCells.push_back(entry.first);
            m_hullDefinition = ship->definitionKey;
        }
        m_missingCells = missingShipVoxels(m_hullCells,m_voxels);
    }
    if (m_mount >= static_cast<int>(m_status.mounts.size())) m_mount = -1;
    if (!m_developer && m_weapon > 0 && !m_status.inventory[m_weapon-1]) m_weapon = 0;
    if (!m_voxels.empty()) {
        glm::vec3 lower(255), upper(0);
        for (const auto& voxel : m_voxels) {
            lower = glm::min(lower, glm::vec3(voxel.cell));
            upper = glm::max(upper, glm::vec3(voxel.cell));
        }
        for (const auto cell : m_missingCells) {
            lower = glm::min(lower, glm::vec3(cell));
            upper = glm::max(upper, glm::vec3(cell));
        }
        m_center = (lower + upper) * 0.5f;
        m_scale = std::min(0.32f, 0.42f/m_aspect) /
            std::max(1.0f, glm::length(upper - lower));
    }
    layout();
}

void StationOutfitter::layout() {
    m_buttons.clear();
    if (m_developer) {
        m_buttons.push_back({{0.79f,0.12f,0.14f,0.04f},"CLOSE / F2",1,true});
        m_buttons.push_back({{0.065f,0.855f,0.20f,0.06f},
            m_tuning ? "ARMORY / T" : "TUNE GUN / T",50,true});
        m_buttons.push_back({{0.275f,0.855f,0.20f,0.06f},
            m_effects ? "ARMORY / E" : "EFFECTS / E",52,true});
        m_buttons.push_back({{0.485f,0.855f,0.20f,0.06f},
            m_rockets ? "GUNS / K" : "ROCKETS / K",59,true});
        if (m_rockets || (m_tuning && !m_effects)) {
            m_buttons.push_back({{0.065f,0.23f,0.08f,0.04f},"Q PREV",53,true});
            m_buttons.push_back({{0.53f,0.23f,0.08f,0.04f},"NEXT R",54,true});
        }
        if (m_tuning || m_effects)
            m_buttons.push_back({{0.69f,0.18f,0.24f,0.045f},
                m_effects ? "SAVE EFFECT" : m_rockets ? "SAVE ROCKET" : "SAVE GUN",58,
                m_settings.status() != SettingsStore::Status::Saving});
        if (m_effects) {
            m_buttons.push_back({{0.69f,0.855f,0.24f,0.06f},"RESET EFFECT",51,true});
            m_buttons.push_back({{0.065f,0.23f,0.08f,0.04f},"Q PREV",53,true});
            m_buttons.push_back({{0.53f,0.23f,0.08f,0.04f},"NEXT R",54,true});
            m_buttons.push_back({{0.65f,0.70f,0.27f,0.04f},"HULL SHIELD",55,true});
            m_buttons.push_back({{0.65f,0.75f,0.27f,0.04f},"SPHERICAL SHIELD",56,true});
            m_buttons.push_back({{0.65f,0.80f,0.27f,0.04f},"GLOBAL / BUDGET",57,true});
        } else if (m_tuning) {
            m_buttons.push_back({{0.69f,0.855f,0.24f,0.06f},m_rockets ? "RESET ROCKET" : "RESET GUN",51,true});
        } else {
            for (std::size_t i = 0; i < WeaponRangeScenario::GunCount; ++i)
                m_buttons.push_back({{0.63f,0.28f+i*0.049f,0.29f,0.044f},
                    WeaponRangeScenario::gunName(i),100+static_cast<int>(i),true});
            m_buttons.push_back({{0.69f,0.855f,0.24f,0.06f},"FIT WEAPON / ENTER",8,
                m_status.alive && m_mount >= 0});
        }
        m_mountPositions.clear();
        for (const auto& mount : m_status.mounts)
            m_mountPositions.push_back(project(glm::vec3(mount.cell)));
        return;
    }
    const bool idle = m_pending == 0;
    m_buttons.push_back({{0.87f,0.10f,0.065f,0.04f},"HIDE",1,true});
    if (m_status.phase == ContractPhase::Station) {
        const char* tabs[]{"OVERVIEW","ARMORY","MARKET","SHIELDS","ROUTE","BAR"};
        for (int i = 0; i < 6; ++i)
            m_buttons.push_back({{0.065f+i*0.142f,0.176f,0.13f,0.046f},tabs[i],60+i,true});
    }
    if (m_status.phase == ContractPhase::Complete || m_status.phase == ContractPhase::Defeat) {
        m_buttons.push_back({{0.61f,0.855f,0.32f,0.06f},
            m_status.ready ? "WAITING FOR PARTY" : "NEW RUN - ENTER",23,idle && !m_status.ready});
    } else if (m_status.phase == ContractPhase::Reward) {
        unsigned count = 0;
        for (auto quantity : m_status.inventory) count += quantity;
        for (int i = 0; i < 3; ++i)
            m_buttons.push_back({{0.085f+i*0.29f,0.72f,0.25f,0.065f},
                !m_status.alive ? "SPECTATING" : m_status.rewardClaimed ? "CHOICE LOCKED" :
                    m_status.loot[i].kind == LootKind::Weapon && count >= ContractInventoryCapacity ? "INVENTORY FULL" :
                    "CLAIM - "+std::to_string(i+1),20+i,
                idle && m_status.alive && !m_status.rewardClaimed &&
                    (m_status.loot[i].kind != LootKind::Weapon || count < ContractInventoryCapacity)});
    } else if (m_map) {
        std::string destination = "TRAVEL - ENTER";
        if (m_status.selectedNode < m_status.route.size()) {
            const auto& node = m_status.route[m_status.selectedNode];
            destination = node.kind == RouteNodeKind::Base ? "TRAVEL - BASE" :
                node.kind == RouteNodeKind::Encounter ? "INVESTIGATE - ENTER" :
                node.level == FlagshipLevel ? "ASSAULT FLAGSHIP" : "TRAVEL - ATK "+std::to_string(node.level);
        }
        m_buttons.push_back({{0.69f,0.855f,0.24f,0.06f},
            m_status.phase == ContractPhase::Complete ? "ROUTE COMPLETE" :
            m_status.ready ? "WAITING FOR PARTY" : destination,9,
            idle && m_status.alive && !m_status.ready && m_status.selectedNode != NoRouteNode &&
                m_status.phase != ContractPhase::Complete});
        if (m_status.phase == ContractPhase::Station && m_status.alive)
            m_buttons.push_back({{0.065f,0.855f,0.23f,0.06f},"BACK TO BASE - ESC",10,true});
        for (std::size_t i = 0; i < m_status.route.size(); ++i) {
            const auto& node = m_status.route[i];
            const auto p = nodePosition(node);
            const bool reachable = m_status.currentNode < m_status.route.size() &&
                (m_status.route[m_status.currentNode].links & (1u << i));
            const auto label = node.kind == RouteNodeKind::Attack ?
                (node.level == FlagshipLevel ? "BOSS" : "ATK "+std::to_string(node.level))
                : node.kind == RouteNodeKind::Base ? "BASE" : "SIGNAL ?";
            m_buttons.push_back({{p.x-0.032f,p.y-0.028f,0.064f,0.056f},label,
                300+static_cast<int>(i),idle && m_status.alive && reachable &&
                    m_status.phase != ContractPhase::Complete});
        }
    } else if (m_defense) {
        const std::uint8_t stacks[]{m_status.energyUpgrades, m_status.damageUpgrades, m_status.shieldUpgrades};
        const char* names[]{"4 REACTOR", "5 PAYLOAD", "6 SHIELD"};
        for (int i = 0; i < 3; ++i) {
            const auto price = 75 + stacks[i] * 25;
            m_buttons.push_back({{0.085f+i*0.29f,0.73f,0.25f,0.05f},
                std::string(names[i])+" + / "+std::to_string(price)+" CR",35+i,
                idle && m_status.alive && stacks[i] < MaxRunUpgradeStacks && m_status.credits >= price});
        }
        for (std::uint8_t id = 1; id <= ShieldCatalogSize; ++id)
            m_buttons.push_back({{0.085f+(id-1)*0.29f,0.555f,0.25f,0.05f},
                m_shieldSelection == id ? "SELECTED" : "SELECT - "+std::to_string(id),
                29+id,idle});
        const auto selected = catalogShield(m_shieldSelection);
        m_buttons.push_back({{0.065f,0.855f,0.23f,0.06f},"BACK TO BASE - ESC",3,true});
        m_buttons.push_back({{0.64f,0.855f,0.29f,0.06f},
            m_status.shieldBuild == m_shieldSelection ? "CURRENTLY EQUIPPED" :
            "BUY AND EQUIP - "+std::to_string(selected.price)+" CR",33,
            idle && m_status.alive && m_status.shieldBuild != m_shieldSelection &&
                m_status.credits >= selected.price});
    } else if (m_bar) {
        m_buttons.push_back({{0.065f,0.855f,0.23f,0.06f},"BACK TO BASE - ESC",45,true});
    } else if (m_market) {
        unsigned count = 0;
        for (auto quantity : m_status.inventory) count += quantity;
        m_buttons.push_back({{0.085f,0.70f,0.36f,0.065f},
            m_status.gun ? "SOLD - NEXT OFFER AT ANOTHER BASE" :
            "BUY - ENTER / " + std::to_string(m_status.gunPrice) + " CR",4,
            idle && !m_status.gun && count < ContractInventoryCapacity &&
            m_status.credits >= m_status.gunPrice});
        int row = 0;
        for (int i = 0; i < WeaponCatalogSize; ++i) {
            if (!m_status.inventory[i]) continue;
            m_buttons.push_back({{0.53f,0.32f+row++*0.055f,0.37f,0.049f},
                catalogWeapon(i+1).name + "  x" + std::to_string(m_status.inventory[i]),
                100+i, idle});
        }
        m_buttons.push_back({{0.53f,0.70f,0.37f,0.065f},
            m_weapon > 0 ? "SELL - S / " + std::to_string(catalogWeapon(m_weapon).price/2) + " CR" :
                "SELECT A STORED WEAPON TO SELL",44,
            idle && m_weapon > 0 && m_status.inventory[m_weapon-1] > 0});
        m_buttons.push_back({{0.065f,0.855f,0.23f,0.06f},"BACK TO BASE - ESC",45,true});
    } else if (!m_equipment) {
        m_buttons.push_back({{0.075f,0.28f,0.41f,0.20f},"ARMORY - A",40,true});
        m_buttons.push_back({{0.515f,0.28f,0.41f,0.20f},"MARKET - M",41,true});
        m_buttons.push_back({{0.075f,0.51f,0.41f,0.20f},"BAR - B",42,true});
        m_buttons.push_back({{0.515f,0.51f,0.41f,0.20f},"HANGAR - H",43,true});
        m_buttons.push_back({{0.075f,0.75f,0.36f,0.055f},"SHIELDS / ENERGY - N",3,true});
        m_buttons.push_back({{0.515f,0.75f,0.41f,0.055f},
            m_status.repairPrice == 0 ? "HULL INTACT" :
                "REPAIR ALL / "+std::to_string(m_status.repairPrice)+" CR",34,
            idle && m_status.alive && !m_status.ready && m_status.repairPrice > 0 &&
                m_status.credits >= m_status.repairPrice});
    } else {
        m_buttons.push_back({{0.065f,0.855f,0.22f,0.06f},"BACK TO BASE - ESC",2,true});
        m_buttons.push_back({{0.30f,0.855f,0.09f,0.06f},"Q - TURN",6,true});
        m_buttons.push_back({{0.40f,0.855f,0.09f,0.06f},"R - TURN",7,true});
        const bool canEquip = idle && m_mount >= 0 && m_weapon > 0 &&
            m_status.inventory[m_weapon-1] > 0 &&
            m_status.mounts[m_mount].weapon != m_weapon;
        m_buttons.push_back({{0.70f,0.855f,0.23f,0.06f},"FIT WEAPON - ENTER",8,canEquip});
        int row = 0;
        for (int i = 0; i < WeaponCatalogSize; ++i) {
            if (!m_status.inventory[i]) continue;
            const auto weapon = catalogWeapon(i+1);
            m_buttons.push_back({{0.63f,0.31f+row++*0.052f,0.275f,0.047f},
                weapon.name + "  x" + std::to_string(m_status.inventory[i]),
                100+i, idle});
        }
    }
    m_mountPositions.clear();
    for (const auto& mount : m_status.mounts) m_mountPositions.push_back(project(glm::vec3(mount.cell)));
}

void StationOutfitter::request(ContractActionKind kind, std::uint8_t weapon, glm::ivec3 cell,
    std::uint8_t node, RewardChoice choice, std::uint8_t shield) {
    if (m_pending) return;
    const auto sequence = m_submit(kind, weapon, cell, node, choice, shield);
    if (!sequence) {
        m_sendFailed = true;
        m_message = "COULD NOT SEND REQUEST - CHECK CONNECTION";
        return;
    }
    m_sendFailed = false;
    m_pending = *sequence;
    m_pendingTime = 0;
    layout();
}

void StationOutfitter::activate(int id) {
    const auto button = std::find_if(m_buttons.begin(), m_buttons.end(),
        [id](const auto& b) { return b.id == id; });
    if (button == m_buttons.end() || !button->enabled) return;
    if (m_developer) {
        m_saveAttempted = false;
        m_saveError.clear();
        if (id == 58) {
            try {
                configuration().save();
                m_saveAttempted = true;
            } catch (const std::exception& error) {
                glow::warning("Could not save developer configuration: %;",error.what());
                m_saveError = "COULD NOT SAVE - SEE LOG AND RETRY";
            }
        }
        if (id == 1) m_visible = false;
        if (id == 50) { m_tuning = !m_tuning; m_effects = false; m_rockets = false; m_slider = -1; m_tuningField = 0; m_weapon = std::min(m_weapon, static_cast<int>(WeaponRangeScenario::GunCount)); }
        if (id == 59) {
            m_rockets = !m_rockets; m_tuning = true; m_effects = false;
            m_weapon = 1; m_slider = -1; m_tuningField = 0;
        }
        if (id == 51) configuration().reset();
        if (id == 52) {
            m_effects = !m_effects; m_tuning = false; m_rockets = false;
            if (m_effects) m_effectGroup = m_weapon-1;
            m_slider = -1; m_tuningField = 0;
        }
        if ((m_rockets || (m_tuning && !m_effects)) && (id == 53 || id == 54)) {
            const int count = m_rockets ? rockets::TypeCount : static_cast<int>(WeaponRangeScenario::GunCount);
            m_weapon = (m_weapon - 1 + (id == 53 ? count - 1 : 1)) % count + 1;
            m_slider = -1; m_tuningField = 0;
        } else if (id >= 53 && id <= 57) {
            if (id == 53) m_effectGroup = (m_effectGroup+CombatEffectSettings::GroupCount-1) %
                CombatEffectSettings::GroupCount;
            if (id == 54) m_effectGroup = (m_effectGroup+1) % CombatEffectSettings::GroupCount;
            if (id == 55) m_effectGroup = CombatEffectSettings::HullShield;
            if (id == 56) m_effectGroup = CombatEffectSettings::SphereShield;
            if (id == 57) m_effectGroup = CombatEffectSettings::Global;
            m_slider = -1; m_tuningField = 0;
        }
        if (id >= 100 && id < 110) { m_weapon = id - 99; m_tuningField = 0; }
        if (id == 8) {
            auto* ship = World::instance()->player().ship();
            if (!ship) throw std::logic_error("Developer armory ship is unavailable.");
            const auto key = WeaponRangeScenario::gunKey(m_weapon - 1);
            const auto cell = m_status.mounts.at(m_mount).cell;
            const auto& mounts = ship->components().hardpoints();
            const auto mount = std::find_if(mounts.begin(), mounts.end(),
                [&](const auto& entry) { return entry->voxel()->cell() == cell; });
            if (mount == mounts.end()) throw std::logic_error("Developer armory mount no longer exists.");
            (*mount)->setMountable(key, true);
            (*mount)->setWeapon(std::shared_ptr<Weapon>(WeaponBuilder(key).build()));
            refreshDeveloper(*World::instance());
        }
        layout();
        return;
    }
    if (id == 1) { m_visible = false; m_equipment = false; }
    if (id == 2) m_equipment = !m_equipment;
    if (id == 3) { m_defense = !m_defense; m_equipment = false; m_market = false; m_bar = false; }
    if (id == 4) request(ContractActionKind::BuyGun);
    if (id == 5) m_map = true;
    if (id == 9) request(ContractActionKind::Ready);
    if (id == 10) m_map = false;
    if (id >= 20 && id <= 22) {
        m_rewardSelection = id - 20;
        request(ContractActionKind::ClaimReward,0,glm::ivec3(0),NoRouteNode,
            static_cast<RewardChoice>(id-19));
    }
    if (id == 23) request(ContractActionKind::NewRun);
    if (id >= 30 && id <= 32) m_shieldSelection = static_cast<std::uint8_t>(id-29);
    if (id == 33) request(ContractActionKind::BuyShield,0,glm::ivec3(0),
        NoRouteNode,RewardChoice::None,m_shieldSelection);
    if (id == 34) request(ContractActionKind::RepairHull);
    if (id == 35) request(ContractActionKind::UpgradeEnergy);
    if (id == 36) request(ContractActionKind::UpgradePayload);
    if (id == 37) request(ContractActionKind::UpgradeShield);
    if (id >= 60 && id <= 65) {
        m_equipment = id == 61;
        m_market = id == 62;
        m_defense = id == 63;
        m_map = id == 64;
        m_bar = id == 65;
        m_weapon = 0;
    }
    if (id >= 40 && id <= 43) {
        m_equipment = id == 40;
        m_market = id == 41;
        m_bar = id == 42;
        m_map = id == 43;
        m_defense = false;
        m_weapon = 0;
    }
    if (id == 44) request(ContractActionKind::SellGun, static_cast<std::uint8_t>(m_weapon));
    if (id == 45) { m_market = false; m_bar = false; }
    if (id == 6) m_rotation -= 0.4f;
    if (id == 7) m_rotation += 0.4f;
    if (id >= 100 && id < 200) m_weapon = id - 99;
    if (id >= 300) request(ContractActionKind::SelectNode,0,glm::ivec3(0),
        static_cast<std::uint8_t>(id-300));
    if (id == 8) request(ContractActionKind::EquipGun,
        static_cast<std::uint8_t>(m_weapon), m_status.mounts[m_mount].cell);
    layout();
}

bool StationOutfitter::closeEquipment() {
    if (developerVisible()) {
        if (m_tuning || m_effects) { m_tuning = false; m_effects = false; m_rockets = false; m_slider = -1; layout(); }
        else m_visible = false;
        return true;
    }
    if (visible() && (m_market || m_bar)) {
        m_market = false;
        m_bar = false;
        layout();
        return true;
    }
    if (visible() && m_defense) {
        m_defense = false;
        layout();
        return true;
    }
    if (!m_status.alive || m_status.phase == ContractPhase::Reward ||
        m_status.phase == ContractPhase::Complete || m_status.phase == ContractPhase::Defeat)
        return false;
    if (visible() && m_map && m_status.phase == ContractPhase::Station) {
        m_map = false;
        layout();
        return true;
    }
    if (!equipmentVisible()) return false;
    m_equipment = false;
    layout();
    return true;
}

bool StationOutfitter::key(int key) {
    if (developerVisible()) {
        if (key == GLFW_KEY_T) activate(50);
        if (key == GLFW_KEY_K) { activate(59); return true; }
        if (key == GLFW_KEY_E) { activate(52); return true; }
        if (m_effects || m_tuning) {
            if (key == GLFW_KEY_Q) activate(53);
            if (key == GLFW_KEY_R) activate(54);
        }
        if (m_effects || m_tuning) {
            const auto menu = configuration();
            const int count = static_cast<int>(menu.fields.size());
            if (key == GLFW_KEY_UP) m_tuningField = (m_tuningField + count - 1) % count;
            if (key == GLFW_KEY_DOWN) m_tuningField = (m_tuningField + 1) % count;
            if (key == GLFW_KEY_LEFT || key == GLFW_KEY_RIGHT) {
                menu.nudge(m_tuningField,key == GLFW_KEY_LEFT ? -1 : 1);
            }
        } else {
            const int mounts = static_cast<int>(m_status.mounts.size());
            if (mounts && (key == GLFW_KEY_LEFT || key == GLFW_KEY_RIGHT))
                m_mount = (m_mount + (key == GLFW_KEY_LEFT ? mounts-1 : 1) + mounts) % mounts;
            if (key == GLFW_KEY_UP || key == GLFW_KEY_DOWN)
                m_weapon = (m_weapon - 1 + (key == GLFW_KEY_UP ? 9 : 1)) % 10 + 1;
            if (key == GLFW_KEY_Q) m_rotation -= 0.4f;
            if (key == GLFW_KEY_R) m_rotation += 0.4f;
            if (key == GLFW_KEY_ENTER) activate(8);
        }
        layout();
        return true;
    }
    if (!m_station) return false;
    if (key == GLFW_KEY_TAB || key == GLFW_KEY_O) {
        m_visible = key == GLFW_KEY_O || !m_visible;
        if (!m_visible) m_equipment = false;
        return true;
    }
    if (m_status.phase == ContractPhase::Complete || m_status.phase == ContractPhase::Defeat) {
        if (key == GLFW_KEY_ENTER) activate(23);
        return true;
    }
    if (m_status.phase == ContractPhase::Reward) {
        if (key >= GLFW_KEY_1 && key <= GLFW_KEY_3) activate(20+key-GLFW_KEY_1);
        if (key == GLFW_KEY_LEFT) m_rewardSelection = (m_rewardSelection+2)%3;
        if (key == GLFW_KEY_RIGHT) m_rewardSelection = (m_rewardSelection+1)%3;
        if (key == GLFW_KEY_ENTER) activate(20+m_rewardSelection);
        return true;
    }
    if (!m_status.alive) return true;
    if (m_status.phase == ContractPhase::Station &&
        (key == GLFW_KEY_A || key == GLFW_KEY_E || key == GLFW_KEY_M ||
            key == GLFW_KEY_B || key == GLFW_KEY_H)) {
        m_visible = true;
        m_defense = false;
        m_equipment = key == GLFW_KEY_A || key == GLFW_KEY_E;
        m_market = key == GLFW_KEY_M;
        m_bar = key == GLFW_KEY_B;
        m_map = key == GLFW_KEY_H;
        m_weapon = 0;
        layout();
        return true;
    }
    if (key == GLFW_KEY_N && m_status.phase == ContractPhase::Station && !m_map) {
        m_visible = true;
        m_defense = !m_defense;
        m_equipment = false;
        m_market = false;
        m_bar = false;
        layout();
        return true;
    }
    if (m_defense) {
        if (m_pending) return true;
        if (key >= GLFW_KEY_4 && key <= GLFW_KEY_6) {
            activate(35+key-GLFW_KEY_4);
            return true;
        }
        if (key >= GLFW_KEY_1 && key <= GLFW_KEY_3)
            m_shieldSelection = static_cast<std::uint8_t>(key-GLFW_KEY_1+1);
        if (key == GLFW_KEY_LEFT) m_shieldSelection = (m_shieldSelection+1)%3+1;
        if (key == GLFW_KEY_RIGHT) m_shieldSelection = m_shieldSelection%3+1;
        layout();
        if (key == GLFW_KEY_ENTER) activate(33);
        return true;
    }
    if (m_map || m_status.phase != ContractPhase::Station) {
        if (key == GLFW_KEY_ENTER) activate(9);
        if (!m_pending && (key == GLFW_KEY_LEFT || key == GLFW_KEY_RIGHT ||
                key == GLFW_KEY_UP || key == GLFW_KEY_DOWN)) {
            const int count = static_cast<int>(m_status.route.size());
            const int step = key == GLFW_KEY_LEFT || key == GLFW_KEY_UP ? -1 : 1;
            for (int i = 1; i <= count; ++i) {
                const int next = (int(m_status.selectedNode) + step*i + count*2) % count;
                const auto button = std::find_if(m_buttons.begin(),m_buttons.end(),
                    [next](const auto& b) { return b.id == 300+next && b.enabled; });
                if (button != m_buttons.end()) { activate(button->id); break; }
            }
        }
        return true;
    }
    if (m_bar) return true;
    if (m_market) {
        if (key == GLFW_KEY_UP || key == GLFW_KEY_DOWN) {
            const int step = key == GLFW_KEY_UP ? WeaponCatalogSize-1 : 1;
            for (int i = 0; i < WeaponCatalogSize; ++i) {
                m_weapon = (m_weapon + step + WeaponCatalogSize-1) % WeaponCatalogSize + 1;
                if (m_status.inventory[m_weapon-1]) break;
            }
        }
        layout();
        if (key == GLFW_KEY_ENTER) activate(4);
        if (key == GLFW_KEY_S) activate(44);
        return true;
    }
    if (!m_equipment) {
        if (key == GLFW_KEY_ENTER) { m_map = true; m_visible = true; layout(); }
    } else {
        if (key == GLFW_KEY_Q) activate(6);
        if (key == GLFW_KEY_R) activate(7);
        const int mounts = static_cast<int>(m_status.mounts.size());
        if (mounts && (key == GLFW_KEY_LEFT || key == GLFW_KEY_RIGHT))
            m_mount = (m_mount + (key == GLFW_KEY_LEFT ? mounts-1 : 1) + mounts) % mounts;
        if (key == GLFW_KEY_UP || key == GLFW_KEY_DOWN) {
            const int step = key == GLFW_KEY_UP ? 5 : 1;
            for (int i = 0; i < 6; ++i) {
                m_weapon = (m_weapon + step + 5) % 6 + 1;
                if (m_status.inventory[m_weapon-1]) break;
            }
        }
        layout();
        if (key == GLFW_KEY_ENTER) activate(8);
    }
    return true;
}

bool StationOutfitter::mouse(int button, int action, glm::vec2 pointer) {
    if (!visible()) return false;
    if (m_developer && (m_tuning || m_effects)) {
        if (button == GLFW_MOUSE_BUTTON_LEFT && action == GLFW_RELEASE) m_slider = -1;
        if (button == GLFW_MOUSE_BUTTON_LEFT && action == GLFW_PRESS) {
            m_slider = configuration().rowAt(configurationLayout(),pointer);
        }
        if (m_slider >= 0) tuneSlider(m_slider, pointer.x);
    }
    m_hover = -1;
    for (const auto& b : m_buttons)
        if (contains(b.bounds,pointer)) m_hover = b.id;
    if (button != GLFW_MOUSE_BUTTON_LEFT) return true;
    int hit = m_hover;
    if (m_equipment && !m_tuning && !m_effects) {
        float nearest = 0.025f;
        for (std::size_t i = 0; i < m_mountPositions.size(); ++i) {
            const float distance = glm::length(pointer-m_mountPositions[i]);
            if (distance < nearest) { hit = 200+static_cast<int>(i); nearest = distance; }
        }
    }
    if (action == GLFW_PRESS) m_pressed = hit;
    if (action == GLFW_RELEASE) {
        const int pressed = m_pressed;
        m_pressed = -1;
        if (hit == pressed && hit >= 0) {
            if (hit >= 200 && hit < 300) m_mount = hit-200;
            else activate(hit);
        }
    }
    return true;
}

glm::vec2 StationOutfitter::project(glm::vec3 cell) const {
    const auto p = cell - m_center;
    const float x = p.x*std::cos(m_rotation) + p.z*std::sin(m_rotation);
    const float z = -p.x*std::sin(m_rotation) + p.z*std::cos(m_rotation);
    return {0.33f+x*m_scale, 0.51f+(-p.y*0.85f+z*0.55f)*m_scale*m_aspect};
}

void StationOutfitter::initialize() {
    m_panel = new glow::Program();
    m_panel->attach(createShaderFromFile(GL_VERTEX_SHADER,"data/shader/hud/hudoverlay.vert"),
        createShaderFromFile(GL_FRAGMENT_SHADER,"data/shader/hud/hudoverlay.frag"));
    m_wire = new glow::Program();
    m_wire->attach(createShaderFromFile(GL_VERTEX_SHADER,"data/shader/ui/wire.vert"),
        createShaderFromFile(GL_FRAGMENT_SHADER,"data/shader/ui/wire.frag"));
    m_backgroundProgram = new glow::Program();
    m_backgroundProgram->attach(
        createShaderFromFile(GL_VERTEX_SHADER,"data/shader/ui/stationbackground.vert"),
        createShaderFromFile(GL_FRAGMENT_SHADER,"data/shader/ui/stationbackground.frag"));
    const char* names[]{"overview", "armory", "market", "bar", "hangar"};
    for (std::size_t i = 0; i < m_backgrounds.size(); ++i) {
        const std::string path = std::string("data/ui/station/") + names[i] + ".dds";
        m_backgrounds[i] = new glow::Texture(GL_TEXTURE_2D);
        if (!DdsTexture::loadImage2d(m_backgrounds[i], path))
            throw std::runtime_error("Could not load station background: " + path);
        m_backgrounds[i]->setParameter(GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        m_backgrounds[i]->setParameter(GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        m_backgrounds[i]->setParameter(GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        m_backgrounds[i]->setParameter(GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    }
    m_buffer = new glow::Buffer(GL_ARRAY_BUFFER);
    m_array = new glow::VertexArrayObject();
    auto* binding = m_array->binding(0);
    binding->setAttribute(0);
    binding->setBuffer(m_buffer,0,sizeof(glm::vec2));
    binding->setFormat(2,GL_FLOAT,GL_FALSE,0);
    m_array->enable(0);
}

void StationOutfitter::rectangle(glm::vec4 b, glm::vec3 color, float opacity) {
    m_panel->use();
    m_panel->setUniform("panelBounds",glm::vec4(b.x*2-1,1-(b.y+b.w)*2,b.z*2,b.w*2));
    m_panel->setUniform("panelColor",color);
    m_panel->setUniform("panelOpacity",opacity);
    m_quad->draw();
}

void StationOutfitter::background(std::size_t index, glm::vec4 b, float zoom, glm::vec2 focus,
    glm::vec2 anchor) {
    m_backgroundProgram->use();
    m_backgroundProgram->setUniform("panelBounds",glm::vec4(b.x*2-1,1-(b.y+b.w)*2,b.z*2,b.w*2));
    m_backgroundProgram->setUniform("background",0);
    // Crop to cover the panel instead of stretching, so voxel blocks stay square.
    GLFWwindow* window = glfwGetCurrentContext();
    int w = 0, h = 0;
    glfwGetWindowSize(window,&w,&h);
    glm::vec2 scale(1.0f);
    if (w > 0 && h > 0 && b.z > 0 && b.w > 0) {
        const float panelAspect = (b.z*w)/(b.w*h), imageAspect = 688.0f/384.0f;
        if (panelAspect < imageAspect) scale.x = panelAspect/imageAspect;
        else scale.y = imageAspect/panelAspect;
    }
    scale /= zoom;
    // The focus point lands on the anchor (screen UV), so it can sit outside the menu panels.
    const glm::vec2 center = glm::clamp(focus+(0.5f-anchor)*scale,scale*0.5f,1.0f-scale*0.5f);
    m_backgroundProgram->setUniform("uvScale",scale);
    m_backgroundProgram->setUniform("uvCenter",center);
    glActiveTexture(GL_TEXTURE0);
    m_backgrounds.at(index)->bind();
    m_quad->draw();
}

void StationOutfitter::text(const std::string& value, glm::vec2 position,
    float height, glm::vec3 color, float width) {
    UiFont::instance()->drawScreen(value,position,height,glm::vec4(color,1),FontAlign::LEFT,width);
}

void StationOutfitter::drawStats(std::uint8_t id, glm::vec2 position, std::uint8_t comparison,
    float scale) {
    const auto p = catalogWeapon(id).profile;
    const auto old = comparison ? catalogWeapon(comparison).profile : p;
    const float bonus = 1.0f + m_status.damageUpgrades *
        Property<float>("contracts.damageRewardBonus").get();
    const auto center = [](const WeaponProfile& w) { return w.isBlast ? 1.0f / splash::normalization(w.radius,w.propagationAngle) : 1.0f; };
    const float values[]{p.speed,p.range,p.shield*p.pellets*bonus,p.armor*p.pellets*bonus*center(p),p.normal*p.pellets*bonus*center(p)};
    const float previous[]{old.speed,old.range,old.shield*old.pellets*bonus,old.armor*old.pellets*bonus*center(old),old.normal*old.pellets*bonus*center(old)};
    const char* names[]{"VELOCITY","TRAVEL DISTANCE","SHIELD DAMAGE","ARMOR DAMAGE","BLOCK DAMAGE"};
    for (int i = 0; i < 5; ++i) {
        std::string value = number(values[i],i >= 2 ? 1 : 0);
        if (i == 0) value += " U/S";
        if (i == 1) value += " U";
        if (comparison && values[i] != previous[i]) {
            const float delta = values[i]-previous[i];
            value += " (" + std::string(delta>0 ? "+" : "") + number(delta,i >= 2 ? 1 : 0) + ")";
        }
        text(names[i],position+glm::vec2(0,i*0.03f)*scale,0.015f*scale,Muted,0.15f*scale);
        text(value,position+glm::vec2(0.17f,i*0.03f)*scale,0.016f*scale,
            values[i]>previous[i] ? Accent : values[i]<previous[i] ? glm::vec3(1,0.65f,0.4f)
            : glm::vec3(0.9f),0.13f*scale);
    }
}

void StationOutfitter::drawShip() {
    const auto outline = [&](glm::ivec3 cell) {
        for (int axis = 0; axis < 3; ++axis) for (int first : {-1,1}) for (int second : {-1,1}) {
            glm::vec3 a(cell), b(cell);
            a[axis] -= 0.5f; b[axis] += 0.5f;
            a[(axis+1)%3] += first*0.5f; b[(axis+1)%3] += first*0.5f;
            a[(axis+2)%3] += second*0.5f; b[(axis+2)%3] += second*0.5f;
            for (auto p : {project(a),project(b)}) m_lines.push_back({p.x*2-1,1-p.y*2});
        }
    };
    m_lines.clear();
    for (const auto& voxel : m_voxels) outline(voxel.cell);
    drawLines({0.19f,0.44f,0.52f,0.34f});
    m_lines.clear();
    for (const auto cell : m_missingCells) outline(cell);
    drawLines(glm::vec4(Missing,0.95f));
    for (std::size_t i = 0; i < m_mountPositions.size(); ++i) {
        const auto p = m_mountPositions[i];
        const bool selected = static_cast<int>(i) == m_mount;
        rectangle({p.x-0.012f,p.y-0.018f,0.024f,0.036f},selected ? Accent : glm::vec3(0.9f,0.62f,0.26f));
        rectangle({p.x-0.009f,p.y-0.014f,0.018f,0.028f},Panel);
        text(std::to_string(i+1),p-glm::vec2(0.004f,0.010f),0.018f,selected ? Accent : glm::vec3(1),0.016f);
    }
}

void StationOutfitter::drawLines(glm::vec4 color) {
    m_wire->use();
    m_wire->setUniform("lineColor",color);
    m_buffer->setData(m_lines.size()*sizeof(glm::vec2),m_lines.data(),GL_DYNAMIC_DRAW);
    m_array->drawArrays(GL_LINES,0,static_cast<GLsizei>(m_lines.size()));
}

glm::vec2 StationOutfitter::nodePosition(const RouteNode& node) const {
    return {0.105f+(node.row % 6)*0.094f,
        0.44f+(node.row >= 6 ? 0.22f : 0.0f)+(int(node.lane)-1)*0.075f};
}

void StationOutfitter::drawRoute() {
    rectangle({0.065f,0.26f,0.57f,0.55f},Surface*0.65f,0.70f);
    rectangle({0.66f,0.26f,0.275f,0.55f},Surface*0.65f,0.70f);
    text("1 PATROL / 2 CROSSFIRE / 3 BLOCKADE / BASE SERVICES / SIGNAL ?",
        {0.085f,0.78f},0.012f,Muted,0.53f);
    for (int pass = 0; pass < 2; ++pass) {
        m_lines.clear();
        for (std::size_t i = 0; i < m_status.route.size(); ++i) {
            for (std::size_t j = 0; j < m_status.route.size(); ++j) {
                if (!(m_status.route[i].links & (1u << j))) continue;
                const bool path = ((m_status.visitedNodes & (1u << i)) &&
                    (m_status.visitedNodes & (1u << j))) ||
                    (i == m_status.currentNode && j == m_status.selectedNode);
                if (path != (pass == 1)) continue;
                for (auto p : {nodePosition(m_status.route[i]),nodePosition(m_status.route[j])})
                    m_lines.push_back({p.x*2-1,1-p.y*2});
            }
        }
        drawLines(pass ? glm::vec4(Accent,0.9f) : glm::vec4(Muted,0.25f));
    }
    text("CURRENT / VISITED = CYAN   SELECTED = AMBER",{0.085f,0.755f},0.012f,Muted,0.53f);
    text("DEPTH 0-5",{0.085f,0.285f},0.012f,Muted,0.53f);
    text("DEPTH 6-11",{0.085f,0.585f},0.012f,Muted,0.53f);
    auto nodeId = m_status.selectedNode;
    if (m_hover >= 300) nodeId = static_cast<std::uint8_t>(m_hover-300);
    if (nodeId < m_status.route.size()) {
        const auto& node = m_status.route[nodeId];
        text(nodeId == m_status.selectedNode ? "SELECTED DESTINATION" : "HOVER PREVIEW",
            {0.68f,0.275f},0.012f,Muted,0.23f);
        text(node.kind == RouteNodeKind::Attack ? contractLevel(node.level).name :
            node.kind == RouteNodeKind::Base ? "STATION STOP" : contractSignal(node.level).name,
            {0.68f,0.32f},0.022f,Accent,0.23f);
        if (node.kind != RouteNodeKind::Base) {
            const auto level = node.kind == RouteNodeKind::Attack ? contractLevel(node.level) : contractSignal(node.level);
            const auto split = level.description.find(' ',level.description.size()/2);
            text(level.description.substr(0,split),{0.68f,0.40f},0.016f,Muted,0.23f);
            if (split != std::string::npos)
                text(level.description.substr(split+1),{0.68f,0.43f},0.016f,Muted,0.23f);
            text(std::to_string(level.reward+25*(node.row-1))+" CR LOOT / +"+
                std::to_string(50+10*node.row)+" CR GUARANTEED",
                {0.68f,0.48f},0.017f,glm::vec3(1),0.23f);
            const auto budget = ContractThreat::budget(node.row, node.level > 1,
                node.kind == RouteNodeKind::Attack && node.level == FlagshipLevel);
            text(level.enemiesPerPlayer == 0 ? "NO HOSTILES" :
                number(budget,1)+" ENEMY TP PER PILOT / VARIED LOADOUTS",
                {0.68f,0.54f},0.016f,Muted,0.23f);
            text(level.enemiesPerPlayer ? "DESTROY ALL HOSTILES" : "CHOOSE ONE SALVAGE REWARD",
                {0.68f,0.60f},0.015f,Muted,0.23f);
            if (level.rescueBonus)
                text("SAVE WINGMAN: +"+std::to_string(level.rescueBonus)+" CR",
                    {0.68f,0.64f},0.015f,Accent,0.23f);
        } else {
            text("ONE NEW PERSONAL GUN OFFER",
                {0.68f,0.42f},0.015f,Muted,0.23f);
            text("SHIELDS AND ENERGY REFILL",
                {0.68f,0.49f},0.015f,Muted,0.23f);
            text("PAID REPAIRS / REBUILDS HULL AND MOUNTS",
                {0.68f,0.56f},0.015f,Muted,0.23f);
        }
        text("PILOTS READY "+std::to_string(m_status.readyPlayers)+"/"+std::to_string(m_status.livingPlayers),
            {0.68f,0.70f},0.018f,glm::vec3(1),0.23f);
        text("CHANGING ROUTE CLEARS PARTY READY",{0.68f,0.755f},0.012f,Muted,0.23f);
    }
}

void StationOutfitter::drawRewards() {
    for (int i = 0; i < 3; ++i) {
        const float x = 0.075f+i*0.29f;
        const bool selected = i == m_rewardSelection;
        rectangle({x,0.27f,0.27f,0.53f},selected ? Accent*0.45f : Surface);
        rectangle({x+0.002f,0.273f,0.266f,0.524f},Panel);
        const auto& offer = m_status.loot[i];
        const bool energy = offer.kind == LootKind::Energy || offer.kind == LootKind::EnergyGenerator;
        const bool generator = offer.kind == LootKind::EnergyGenerator || offer.kind == LootKind::ShieldGenerator;
        const unsigned gain = generator ? 2 : 1;
        const std::string bonus = generator ? "UP TO +" : "+";
        const char* heading = offer.kind == LootKind::Credits ? "SALVAGE CREDITS" :
            offer.kind == LootKind::Weapon ? "INTACT WEAPON" :
            offer.kind == LootKind::EnergyGenerator ? "INTACT REACTOR" :
            offer.kind == LootKind::ShieldGenerator ? "INTACT SHIELD GENERATOR" :
            offer.kind == LootKind::Energy ? "REACTOR UPGRADE" :
            offer.kind == LootKind::Payload ? "PAYLOAD AMPLIFIER" :
            offer.item ? "SHIELD SALVAGE" : "SHIELD CAPACITOR";
        text(heading,{x+0.014f,0.30f},0.019f,Accent,0.24f);
        if (offer.kind == LootKind::Weapon) {
            const auto weapon = catalogWeapon(offer.item);
            UiFont::instance()->drawWeaponIcon(offer.item,{x+0.085f,0.35f,0.09f,0.12f});
            text(weapon.name,{x+0.014f,0.49f},0.021f,glm::vec3(1),0.24f);
            text(weapon.role,{x+0.014f,0.525f},0.013f,Accent,0.24f);
            drawStats(offer.item,{x+0.014f,0.565f},0,0.8f);
            text("INVENTORY / FIT AT BASE",{x+0.014f,0.695f},0.012f,Muted,0.24f);
        } else {
            const std::string value = offer.kind == LootKind::Credits ?
                "+"+std::to_string(offer.amount)+" CR" : energy ?
                bonus+std::to_string(25*gain)+"% BASE ENERGY" : offer.kind == LootKind::Payload ?
                "+"+number(100*Property<float>::get("contracts.damageRewardBonus"))+"% BASE DAMAGE" :
                offer.item ? catalogShield(offer.item).name :
                bonus+number(100*gain*Property<float>::get("contracts.shieldRewardBonus"))+"% BASE SHIELD";
            text(value,{x+0.014f,0.40f},0.027f,glm::vec3(1),0.24f);
            text(offer.kind == LootKind::Credits ? "SAVE FOR BASE UPGRADES" :
                energy ? "CAPACITY AND REGENERATION" :
                offer.kind == LootKind::Payload ? "MORE DAMAGE, SAME ENERGY COST" :
                offer.item ? "REPLACES CURRENT SHIELD" : "HIGH SHIELDS REDUCE GUN ENERGY",
                {x+0.014f,0.50f},0.013f,Muted,0.24f);
            text("APPLIES IMMEDIATELY",{x+0.014f,0.56f},0.013f,Accent,0.24f);
        }
    }
    text("BUILD "+number(m_status.threatPoints,1)+" TP / "+
        std::to_string(m_status.damageUpgrades)+" PAYLOAD / "+
        std::to_string(m_status.shieldUpgrades)+" SHIELD / "+
        std::to_string(m_status.energyUpgrades)+" REACTOR / MISSION PAYMENT BANKED",
        {0.085f,0.82f},0.013f,Muted,0.84f);
    text(!m_status.alive ? "SHIP LOST - WAITING FOR SURVIVORS. NO REVIVES THIS RUN." :
        m_status.rewardClaimed ? "REWARD CLAIMED - WAITING FOR THE OTHER PILOTS" :
        "ONE PERSONAL CHOICE. THE OTHER TWO REWARDS ARE LEFT BEHIND.",
        {0.085f,0.86f},0.018f,Accent,0.84f);
}

void StationOutfitter::drawSummary() {
    rectangle({0.065f,0.27f,0.87f,0.53f},Surface*0.65f);
    text(m_status.phase == ContractPhase::Complete ? "SECTOR SECURED" : "PARTY WIPED",
        {0.09f,0.31f},0.038f,Accent,0.65f);
    text(m_status.alive ? "YOUR PILOT SURVIVED" : "YOUR SHIP WAS LOST",
        {0.09f,0.39f},0.019f,glm::vec3(1),0.7f);
    const auto seconds = m_status.elapsedTicks /
        static_cast<std::uint64_t>(SimulationTickRunner::TickRate);
    const auto signals = std::count_if(m_status.route.begin(), m_status.route.end(),
        [this](const auto& node) {
            const auto index = &node - m_status.route.data();
            return node.kind == RouteNodeKind::Encounter &&
                (m_status.visitedNodes & (1u << index));
        });
    const std::string left[]{
        "ATTACKS CLEARED  "+std::to_string(m_status.attacksCleared),
        "HOSTILES DEFEATED  "+std::to_string(m_status.enemiesDefeated),
        "BASES VISITED  "+std::to_string(m_status.basesVisited),
        "SIGNALS INVESTIGATED  "+std::to_string(signals),
        "RUN TIME  "+std::to_string(seconds/60)+" M "+std::to_string(seconds%60)+" S"};
    const std::string right[]{
        "CREDITS EARNED  "+std::to_string(m_status.creditsEarned),
        "CREDITS UNSPENT  "+std::to_string(m_status.credits),
        "WEAPONS SALVAGED  "+std::to_string(m_status.weaponsFound),
        "PAYLOAD / SHIELD UPGRADES  "+std::to_string(m_status.damageUpgrades)+" / "+
            std::to_string(m_status.shieldUpgrades),
        "RESTART READY  "+std::to_string(m_status.readyPlayers)+" / "+std::to_string(m_status.players)};
    for (int i = 0; i < 5; ++i) {
        text(left[i],{0.09f,0.48f+i*0.057f},0.018f,glm::vec3(1),0.39f);
        text(right[i],{0.53f,0.48f+i*0.057f},0.018f,glm::vec3(1),0.38f);
    }
    text("NEW RUN RESETS SHIPS, CREDITS, INVENTORY, UPGRADES AND THE MAP.",
        {0.065f,0.865f},0.013f,Muted,0.53f);
}

void StationOutfitter::drawDefense() {
    const auto current = catalogShield(m_status.shieldBuild);
    const float bonus = 1.0f + m_status.shieldUpgrades *
        Property<float>("contracts.shieldRewardBonus").get();
    for (std::uint8_t id = 1; id <= ShieldCatalogSize; ++id) {
        const auto shield = catalogShield(id);
        const float x = 0.075f+(id-1)*0.29f;
        rectangle({x,0.26f,0.27f,0.37f},id == m_shieldSelection ? Accent*0.65f : Surface);
        rectangle({x+0.002f,0.263f,0.266f,0.364f},Panel);
        text(shield.name,{x+0.015f,0.275f},0.027f,Accent,0.24f);
        text(shield.role,{x+0.015f,0.325f},0.013f,Muted,0.24f);
        text("CAPACITY  "+number(shield.capacity*bonus)+" HP",
            {x+0.015f,0.365f},0.017f,glm::vec3(1),0.24f);
        text("REGEN  "+number(shield.regeneration)+" HP/S",
            {x+0.015f,0.400f},0.017f,glm::vec3(1),0.24f);
        text("AFTER HIT  "+number(shield.rechargeDelay,1)+" S",
            {x+0.015f,0.435f},0.017f,glm::vec3(1),0.24f);
        text("BROKEN  "+number(std::max(5.0f,shield.rechargeDelay),1)+" S QUIET",
            {x+0.015f,0.470f},0.014f,Muted,0.24f);
        text(m_status.shieldBuild == id ? "EQUIPPED" : std::to_string(shield.price)+" CR",
            {x+0.015f,0.505f},0.021f,Accent,0.24f);
    }
    text("FITTED: "+current.name+" / "+number(m_status.shieldCapacity)+" HP / "+
        number(m_status.threatPoints,1)+" TP",
        {0.085f,0.65f},0.016f,Accent,0.84f);
    text("REACTOR  "+number(m_status.weaponEnergyCapacity)+" ENERGY / "+
        number(m_status.weaponEnergyRegeneration)+" E/S, RECHARGING WHILE FIRING",
        {0.085f,0.68f},0.015f,glm::vec3(1),0.84f);
}

void StationOutfitter::setLocalFlight(Ship* ship) {
    if (!ship) { m_localFlight.reset(); return; }
    FlightResources resources;
    for (const auto& slot : ship->components().shieldSlots()) if (slot->shield()) {
        const auto& shield = *slot->shield();
        resources.shieldHP += shield.hp();
        resources.shieldCapacity += shield.maxHP();
        resources.shieldRegeneration += shield.regeneration();
        resources.shieldRechargeRemaining = std::max(resources.shieldRechargeRemaining, shield.rechargeRemaining());
        for (std::uint8_t id = 0; id <= ShieldCatalogSize; ++id)
            if (catalogShield(id).key == shield.equipmentKey()) resources.shieldBuild = id;
    }
    const auto& components = ship->components();
    resources.weaponEnergy = components.weaponEnergy();
    resources.weaponEnergyCapacity = components.weaponEnergyCapacity();
    resources.weaponEnergyRegeneration = components.weaponEnergyRegeneration();
    resources.weaponEnergyRechargeRemaining = components.weaponEnergyRechargeRemaining();
    m_localFlight = resources;
}

void StationOutfitter::drawFlightResources() {
    FlightResources r;
    if (m_localFlight) {
        r = *m_localFlight;
    } else {
        r = {m_status.shieldBuild, m_status.shieldHP, m_status.shieldCapacity, m_status.shieldRegeneration,
            m_status.shieldRechargeRemaining, m_status.weaponEnergy, m_status.weaponEnergyCapacity,
            m_status.weaponEnergyRegeneration, m_status.weaponEnergyRechargeRemaining};
    }
    if (!m_localFlight && m_status.selectedNode < m_status.route.size() &&
        m_status.route[m_status.selectedNode].kind == RouteNodeKind::Encounter &&
        m_status.route[m_status.selectedNode].level == static_cast<std::uint8_t>(SignalKind::Distress)) {
        const auto distress = contractSignal(static_cast<std::uint8_t>(SignalKind::Distress));
        const bool alive = m_status.reward > distress.reward;
        rectangle({0.33f,0.055f,0.34f,0.039f},Panel);
        text(alive ? "PROTECT WINGMAN / +"+std::to_string(distress.rescueBonus)+" CR" :
            "WINGMAN LOST / CLEAR HOSTILES",{0.345f,0.065f},0.015f,
            alive ? Accent : glm::vec3(1,0.55f,0.3f),0.31f);
    }
    const auto bar = [&](float x, const std::string& title, float value, float maximum,
            const std::string& detail, glm::vec3 color) {
        rectangle({x,0.79f,0.30f,0.115f},Panel);
        text(title,{x+0.012f,0.802f},0.016f,color,0.275f);
        const float fraction = maximum > 0 ? glm::clamp(value/maximum,0.0f,1.0f) : 0;
        rectangle({x+0.012f,0.835f,0.276f,0.012f},Surface*2.0f);
        if (fraction > 0)
            rectangle({x+0.012f,0.835f,0.276f*fraction,0.012f},color);
        text(number(value)+" / "+number(maximum),{x+0.012f,0.858f},0.016f,glm::vec3(1),0.125f);
        text(detail,{x+0.145f,0.86f},0.012f,color,0.14f);
    };
    const auto shield = catalogShield(r.shieldBuild);
    const bool broken = r.shieldHP <= 0;
    const auto shieldDetail = r.shieldCapacity <= 0 ? std::string("NO SHIELD FITTED") :
        r.shieldRechargeRemaining > 0
        ? "WAIT "+number(r.shieldRechargeRemaining,1)+" S"
        : r.shieldHP < r.shieldCapacity
            ? "+"+number(r.shieldRegeneration)+" HP/S" : "FULL CHARGE";
    bar(0.04f,(broken ? "SHIELD BROKEN / " : "SHIELD / ")+shield.name,
        r.shieldHP,r.shieldCapacity,shieldDetail,
        broken ? glm::vec3(1,0.55f,0.3f) : Accent);
    const bool low = r.weaponEnergy < r.weaponEnergyCapacity*0.25f;
    const auto energyDetail = r.weaponEnergyRechargeRemaining > 0
        ? "WAIT "+number(r.weaponEnergyRechargeRemaining,1)+" S"
        : r.weaponEnergy < r.weaponEnergyCapacity
            ? "+"+number(r.weaponEnergyRegeneration)+" E/S" : "FULL RESERVE";
    bar(0.66f,low ? "ENERGY LOW / EASE OFF" : "WEAPON ENERGY",
        r.weaponEnergy,r.weaponEnergyCapacity,energyDetail,
        low ? glm::vec3(1,0.72f,0.3f) : glm::vec3(0.65f,0.65f,1));
    if (!m_localFlight && !low && m_status.run == 1 && m_status.attacksCleared == 0)
        text("TWO PULSE GUNS FIRE NONSTOP",
            {0.672f,0.916f},0.013f,Muted,0.275f);
}

void StationOutfitter::drawConfiguration() {
    const auto menu = configuration();
    const auto layout = configurationLayout();
    for (std::size_t i = 0; i < menu.fields.size(); ++i) {
        const auto& field = menu.fields[i];
        const float value = menu.value(i);
        const float y = layout.top+i*layout.step;
        text(field.label,{0.085f,y+0.01f},layout.fontHeight,
            static_cast<int>(i) == m_tuningField ? Accent : Muted,layout.labelWidth);
        rectangle({layout.sliderLeft,y+0.012f,layout.sliderWidth,0.016f},Surface);
        const float fraction = glm::clamp((value-field.minimum)/(field.maximum-field.minimum),0.0f,1.0f);
        rectangle({layout.sliderLeft,y+0.012f,layout.sliderWidth*fraction,0.016f},Accent*0.55f);
        rectangle({layout.sliderLeft+(layout.sliderWidth-0.004f)*fraction,y+0.007f,0.004f,0.026f},Accent);
        text(number(value,field.integer ? 0 : 2),{layout.valueLeft,y+0.01f},
            layout.fontHeight+0.002f,glm::vec3(1),layout.valueWidth);
    }
}

void StationOutfitter::drawDeveloper() {
    rectangle({0.035f,0.085f,0.93f,0.87f},Panel);
    text(m_effects ? "DEVELOPER / COMBAT EFFECTS" :
        m_rockets ? "DEVELOPER / ROCKET TUNING" : m_tuning ? "DEVELOPER / GUN TUNING" : "DEVELOPER / ARMORY",
        {0.065f,0.12f},0.028f,Accent,0.65f);
    text("LIVE CHANGES / EXPLICIT SAVE / CONTRACT RUN UNCHANGED",
        {0.065f,0.19f},0.013f,Muted,0.56f);
    if (m_tuning || m_effects) {
        const auto status = m_settings.status();
        const std::string message = !m_saveError.empty() ? m_saveError :
            !m_saveAttempted ? "SAVE KEEPS THIS GROUP ONLY / RESET RESTORES AUTHORED DEFAULTS" :
            status == SettingsStore::Status::Saving ? "SAVING IN THIS BROWSER..." :
            status == SettingsStore::Status::Failed ? "BROWSER SAVE FAILED - CHECK STORAGE AND RETRY" :
            "CONFIGURATION SAVED";
        text(message,{0.065f,0.925f},0.012f,Muted,0.87f);
    }
    if (m_effects) {
        auto& settings = m_combatEffects.settings;
        text(settings.name(m_effectGroup),{0.16f,0.24f},0.021f,Accent,0.35f);
        drawConfiguration();
        rectangle({0.64f,0.30f,0.28f,0.39f},Surface*0.55f);
        text("LIVE PREVIEW",{0.66f,0.31f},0.016f,Accent,0.24f);
        text("SHIELDS: IDLE / HIT / BREAK / RECHARGE",{0.65f,0.67f},0.009f,Muted,0.27f);
        text("Q-R GROUP / ARROWS FINE ADJUST / DRAG SLIDERS",
            {0.085f,0.81f},0.012f,Muted,0.53f);
    } else if (m_tuning) {
        text(m_rockets ? rocketTuning().name() : WeaponRangeScenario::gunName(m_weapon-1),{0.16f,0.24f},0.021f,Accent,0.35f);
        drawConfiguration();
        if (m_rockets || tuning().splash()) {
            const auto menu = configuration();
            const auto find = [&](const char* label, float fallback) {
                for (std::size_t i = 0; i < menu.fields.size(); ++i)
                    if (menu.fields[i].label == label) return menu.value(i);
                return fallback;
            };
            const float radius = find(m_rockets ? "BLAST RADIUS" : "SPLASH RADIUS", 0);
            const float cone = find("PROPAGATION DEGREES", 360);
            const float carry = find("PENETRATION", 1);
            const float center = find("CENTER DAMAGE", 0);
            const float total = center * splash::normalization(radius, cone);
            const float depth = splash::estimateDepth(total, radius, cone, carry);
            text("TOTAL "+number(total,0)+" HP OVER THE BLAST / DEPTH "+number(depth,1)+" VOXELS OF 50 HP",
                {0.085f,0.78f},0.012f,Accent,0.83f);
        }
        text(m_rockets ? "Q-R ROCKET / DRAG SLIDERS / UP-DOWN SELECT / LEFT-RIGHT FINE ADJUST" :
            "Q-R GUN / DRAG SLIDERS / UP-DOWN SELECT / LEFT-RIGHT FINE ADJUST",
            {0.085f,0.81f},0.013f,Muted,0.83f);
    } else {
        background(1,{0.065f,0.26f,0.53f,0.55f});
        rectangle({0.065f,0.26f,0.53f,0.55f},Panel,0.30f);
        drawShip();
        text(m_mount >= 0 ? "MOUNT "+std::to_string(m_mount+1)+" SELECTED" : "NO WEAPON MOUNTS",
            {0.085f,0.76f},0.017f,Accent,0.49f);
        if (m_mount >= 0) {
            const auto id = m_status.mounts[m_mount].weapon;
            text(id ? "FITTED: "+WeaponRangeScenario::gunName(id-1) : "FITTED: EMPTY",
                {0.085f,0.79f},0.015f,Muted,0.49f);
        }
        text("ARROWS SELECT / ENTER FIT / Q-R ROTATE",{0.085f,0.82f},0.012f,Muted,0.49f);
    }
    for (const auto& button : m_buttons) {
        const bool selected = button.id == m_hover || button.id == m_weapon+99;
        rectangle(button.bounds,selected ? Accent*0.45f : Surface);
        text(button.label,{button.bounds.x+0.012f,button.bounds.y+0.012f},
            0.014f,button.enabled ? glm::vec3(1) : Muted,button.bounds.z-0.024f);
    }
}


void StationOutfitter::draw() {
    const bool flight = ((m_status.phase == ContractPhase::Mission && m_status.alive) || m_localFlight) &&
        Property<bool>("vfx.drawhud").get();
    if (!visible() && !flight) {
        m_scene = static_cast<std::size_t>(-1);
        return;
    }
    GLint program, array, buffer, sourceRgb, destinationRgb, sourceAlpha, destinationAlpha;
    GLint activeTexture, texture;
    glGetIntegerv(GL_CURRENT_PROGRAM, &program);
    glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &array);
    glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &buffer);
    glGetIntegerv(GL_BLEND_SRC_RGB, &sourceRgb);
    glGetIntegerv(GL_BLEND_DST_RGB, &destinationRgb);
    glGetIntegerv(GL_BLEND_SRC_ALPHA, &sourceAlpha);
    glGetIntegerv(GL_BLEND_DST_ALPHA, &destinationAlpha);
    glGetIntegerv(GL_ACTIVE_TEXTURE, &activeTexture);
    glActiveTexture(GL_TEXTURE0);
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &texture);
    if (!m_panel) initialize();
    const bool depth = glIsEnabled(GL_DEPTH_TEST), blend = glIsEnabled(GL_BLEND), cull = glIsEnabled(GL_CULL_FACE);
    glDisable(GL_DEPTH_TEST); glDisable(GL_CULL_FACE);
    glEnable(GL_BLEND); glBlendFunc(GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA);
    double x,y; int w,h;
    glfwGetCursorPos(glfwGetCurrentContext(),&x,&y);
    glfwGetWindowSize(glfwGetCurrentContext(),&w,&h);
    if (w>0 && h>0) mouse(-1,-1,{x/w,y/h});
    if (m_developer) {
        drawDeveloper();
    } else if (flight) {
        drawFlightResources();
    } else {
    const bool summary = m_status.phase == ContractPhase::Complete || m_status.phase == ContractPhase::Defeat;
    const bool rewards = m_status.phase == ContractPhase::Reward;
    // Full-screen voxel scene per section; panels below only dim what the text needs.
    const std::size_t scene = summary || rewards ? 0 : m_map ? 4 : m_market ? 2 : m_bar ? 3 :
        (m_equipment || m_defense) ? 1 : 0;
    // Per scene (overview, armory, market, bar, hangar): focus point in image UV, where it
    // lands on screen once the menu is open, and a colour tint that keeps text readable.
    static const glm::vec2 focus[]{{0.50f,0.50f},{0.50f,0.58f},{0.36f,0.55f},{0.66f,0.58f},{0.62f,0.50f}};
    static const glm::vec2 anchor[]{{0.50f,0.52f},{0.33f,0.56f},{0.50f,0.52f},{0.50f,0.52f},{0.78f,0.52f}};
    static const glm::vec3 tint[]{{0.03f,0.08f,0.20f},{0.0f,0.10f,0.13f},{0.14f,0.07f,0.0f},
        {0.12f,0.05f,0.02f},{0.0f,0.07f,0.16f}};
    const double now = glfwGetTime();
    if (m_scene != scene) { m_scene = scene; m_sceneStart = now; }
    // The scene first zooms toward its focus point alone, then the menu opens.
    const float zoomTime = 1.1f, zoomDepth = 1.4f;
    const float t = glm::clamp(static_cast<float>(now-m_sceneStart)/zoomTime,0.0f,1.0f);
    const float eased = t*t*(3.0f-2.0f*t);
    background(scene,{0.0f,0.0f,1.0f,1.0f},1.0f+(zoomDepth-1.0f)*eased,focus[scene],
        glm::mix(glm::vec2(0.5f),anchor[scene],eased));
    if (t < 1.0f) {
        glUseProgram(program); glBindVertexArray(array); glBindBuffer(GL_ARRAY_BUFFER,buffer);
        glBindTexture(GL_TEXTURE_2D,texture); glActiveTexture(activeTexture);
        glBlendFuncSeparate(sourceRgb,destinationRgb,sourceAlpha,destinationAlpha);
        if (!depth) glDisable(GL_DEPTH_TEST); else glEnable(GL_DEPTH_TEST);
        if (!blend) glDisable(GL_BLEND);
        if (cull) glEnable(GL_CULL_FACE);
        return;
    }
    rectangle({0.0f,0.0f,1.0f,1.0f},tint[scene],0.38f);
    rectangle({0.035f,0.085f,0.93f,0.145f},Panel,0.88f);
    rectangle({0.035f,0.085f,0.004f,0.145f},Accent);
    rectangle({0.065f,0.23f,0.87f,0.002f},Surface*2.0f);
    rectangle({0.035f,0.918f,0.93f,0.037f},Panel,0.88f);
    if (summary || rewards || m_defense)
        rectangle({0.035f,0.235f,0.93f,0.68f},Panel,0.82f);
    else if (m_bar)
        rectangle({0.065f,0.26f,0.87f,0.55f},Panel,0.40f);
    

    text(summary ? "RUN "+std::to_string(m_status.run)+" / DEBRIEF" : rewards ? "CHOOSE YOUR SALVAGE" :
        m_map ? "HANGAR / SECTOR ROUTE" : m_defense ? "SHIELDS / REACTOR" :
        m_market ? "STATION MARKET" : m_bar ? "STATION BAR" :
        m_equipment ? "ARMORY / SHIP EQUIPMENT" : "STATION SERVICES",
        {0.065f,0.098f},0.031f,Accent,0.52f);
    rectangle({0.645f,0.088f,0.205f,0.06f},Surface,0.95f);
    rectangle({0.645f,0.088f,0.004f,0.06f},Accent);
    text("CREDITS",{0.66f,0.093f},0.011f,Muted,0.18f);
    text(std::to_string(m_status.credits)+" CR",{0.66f,0.114f},0.022f,glm::vec3(1),0.18f);
    if (m_status.damageUpgrades || m_status.shieldUpgrades)
        text("RUN STACKS: "+std::to_string(m_status.damageUpgrades)+" PAYLOAD / "+
            std::to_string(m_status.shieldUpgrades)+" SHIELD",
            {0.645f,0.152f},0.012f,Accent,0.28f);
    text(summary ? "EVERY CONNECTED PILOT MUST CONFIRM A FRESH RUN." :
        rewards ? "EACH SURVIVING PILOT CHOOSES ONE REWARD." :
        !m_status.alive ? "SHIP LOST. SPECTATING THE SURVIVORS - NO REVIVES THIS RUN." :
        m_defense ? "BUY AND EQUIP A BUILD. REPLACES THE OLD SHIELD; NO REFUND. ENERGY IS SEPARATE." :
        m_map ? "CHOOSE A CONNECTED NODE. SURVIVING PILOTS CONFIRM BEFORE TRAVEL."
        : m_market ? "BUY THE STATION OFFER OR SELL STORED WEAPONS FOR HALF PRICE."
        : m_bar ? "TAKE A BREAK BETWEEN SORTIES."
        : m_equipment ? "SELECT A WEAPON MOUNT, THEN CHOOSE A STORED WEAPON"
        : "SELECT A STATION SECTION OR USE ITS HOTKEY.",{0.065f,0.145f},0.016f,Muted,0.56f);
    if (!m_map && !summary && !rewards && !m_defense && (m_equipment || m_market)) {
        rectangle({0.065f,0.26f,m_equipment ? 0.54f : 0.405f,0.55f},Surface*0.65f,m_equipment ? 0.45f : 0.72f);
        rectangle({m_equipment ? 0.615f : 0.475f,0.26f,m_equipment ? 0.32f : 0.46f,0.55f},Surface*0.65f,0.72f);
    }
    if (summary) drawSummary();
    else if (rewards) drawRewards();
    else if (m_defense) drawDefense();
    else if (m_map) {
        drawRoute();
    } else if (m_bar) {
        rectangle({0.065f,0.26f,0.87f,0.55f},Surface*0.65f,0.55f);
        text("THE LAST PORT",{0.10f,0.34f},0.032f,Accent,0.65f);
        text("GAMBLING IS NOT AVAILABLE YET.",{0.10f,0.44f},0.022f,glm::vec3(1),0.70f);
        text("NO CREDITS WILL BE SPENT.",{0.10f,0.49f},0.016f,Muted,0.70f);
    } else if (m_market) {
        const auto offer = catalogWeapon(m_status.offer);
        text("BUY / ONE OFFER PER VISIT",{0.085f,0.285f},0.016f,Accent,0.34f);
        UiFont::instance()->drawWeaponIcon(m_status.offer,{0.085f,0.325f,0.09f,0.12f});
        text(offer.name,{0.19f,0.34f},0.022f,glm::vec3(1),0.22f);
        text(offer.role,{0.19f,0.385f},0.014f,Accent,0.22f);
        drawStats(m_status.offer,{0.085f,0.46f});
        text("ENERGY / SHOT  "+number(offer.energyCost,1),
            {0.085f,0.625f},0.015f,Accent,0.34f);
        unsigned stored = 0;
        for (auto quantity : m_status.inventory) stored += quantity;
        text("SELL / INVENTORY  "+std::to_string(stored)+"/64",{0.53f,0.285f},0.016f,Accent,0.37f);
        if (!stored) text("NO STORED WEAPONS",{0.53f,0.38f},0.018f,Muted,0.37f);
        text("EQUIPPED WEAPONS CANNOT BE SOLD",{0.53f,0.66f},0.013f,Muted,0.37f);
    } else if (m_equipment) {
        drawShip();
        unsigned stored = 0;
        for (auto quantity : m_status.inventory) stored += quantity;
        text("INVENTORY  "+std::to_string(stored)+"/64",{0.63f,0.275f},
            0.015f,Accent,0.27f);
        text("SHIP STRUCTURE / WEAPON MOUNTS",{0.085f,0.285f},0.015f,Accent,0.45f);
        text(m_voxels.empty() ? "WAITING FOR SHIP GEOMETRY" : m_missingCells.empty() ? "STRUCTURE INTACT" :
            "RED GHOSTS: "+std::to_string(m_missingCells.size())+" MISSING VOXELS / REPAIR AT BASE",
            {0.085f,0.32f},0.012f,m_missingCells.empty() ? Muted : Missing,0.45f);
        if (m_voxels.empty()) text("WAITING FOR SHIP GEOMETRY",{0.12f,0.5f},0.019f,Muted,0.40f);
        text(m_mount < 0 ? "CLICK A NUMBERED MOUNT" : "MOUNT "+std::to_string(m_mount+1)+" SELECTED",
            {0.085f,0.735f},0.017f,Accent,0.45f);
        const auto mounted = m_mount >= 0 ? m_status.mounts[m_mount].weapon : 0;
        if (mounted) text("FITTED: "+catalogWeapon(mounted).name,{0.085f,0.77f},0.016f,Muted,0.45f);
        if (m_weapon > 0) {
            const auto profile = catalogWeapon(m_weapon).profile;
            text(profile.pellets > 1 ? "8 PELLETS / VOLLEY TOTALS" :
                profile.radius > 0 ? "SPLASH / SHARED TOTAL BUDGET" : "REFERENCE IMPACT DAMAGE",
                {0.63f,0.628f},0.011f,Muted,0.28f);
            drawStats(static_cast<std::uint8_t>(m_weapon),{0.63f,0.65f},mounted);
            text("ENERGY / SHOT  "+number(catalogWeapon(m_weapon).energyCost,1),
                {0.63f,0.808f},0.012f,Accent,0.28f);
            UiFont::instance()->drawWeaponIcon(m_weapon,{0.50f,0.70f,0.075f,0.10f});
        } else {
            text(stored ? "SELECT AN INVENTORY WEAPON" : "NO STORED WEAPONS",
                {0.63f,0.69f},0.015f,Muted,0.27f);
            if (!stored) text("BUY A WEAPON AT BASE",{0.63f,0.73f},0.015f,Muted,0.27f);
        }
    } else {
        text("HULL: "+std::to_string(Property<int>::get("contracts.hullVoxelRepairPrice",1))+
            " CR / ARMED MOUNT: HALF GUN PRICE",
            {0.515f,0.82f},0.012f,Muted,0.41f);
        text(std::to_string(m_status.missingHullBlocks)+" MISSING BLOCKS / SURVIVING VOXELS RECOVER AFTER COMBAT",
            {0.515f,0.847f},0.011f,Muted,0.41f);
    }
    for (const auto& button : m_buttons) {
        const bool routeNode = button.id >= 300;
        const int node = button.id-300;
        const bool chosen = routeNode && node == m_status.selectedNode;
        const bool visited = routeNode && (m_status.visitedNodes & (1u << node));
        const bool selected = button.id == m_hover || (rewards && button.id == 20+m_rewardSelection) ||
            (button.id>=100 && button.id<200 && button.id==m_weapon+99);
        if (button.id >= 40 && button.id <= 43) {
            const glm::vec3 colors[]{
                {0.22f,0.57f,0.68f}, {0.54f,0.47f,0.22f},
                {0.45f,0.29f,0.52f}, {0.24f,0.46f,0.39f}};
            const char* descriptions[]{
                "FIT WEAPONS TO YOUR SHIP", "BUY AND SELL EQUIPMENT",
                "GAMBLING / COMING SOON", "CHOOSE YOUR NEXT DESTINATION"};
            const auto color = colors[button.id-40];
            const auto border = selected ? color : color*0.45f;
            rectangle({button.bounds.x,button.bounds.y,button.bounds.z,0.004f},border);
            rectangle({button.bounds.x,button.bounds.y+button.bounds.w-0.004f,button.bounds.z,0.004f},border);
            rectangle({button.bounds.x,button.bounds.y,0.003f,button.bounds.w},border);
            rectangle({button.bounds.x+button.bounds.z-0.003f,button.bounds.y,0.003f,button.bounds.w},border);
            rectangle(button.bounds+glm::vec4(0.003f,0.004f,-0.006f,-0.008f),Panel,
                selected ? 0.0f : 0.12f);
            rectangle({button.bounds.x+0.003f,button.bounds.y+0.12f,
                button.bounds.z-0.006f,0.076f},Panel,0.90f);
            rectangle({button.bounds.x+0.012f,button.bounds.y+0.13f,0.005f,0.055f},color);
            text(button.label,{button.bounds.x+0.027f,button.bounds.y+0.127f},0.022f,
                selected ? glm::vec3(1) : color*1.6f,0.35f);
            text(descriptions[button.id-40],{button.bounds.x+0.027f,button.bounds.y+0.163f},
                0.012f,Muted,0.35f);
            continue;
        }
        if (button.id >= 60 && button.id <= 65) {
            const bool current = button.id-60 == (m_equipment ? 1 : m_market ? 2 : m_defense ? 3 :
                m_map ? 4 : m_bar ? 5 : 0);
            rectangle(button.bounds,current ? Accent*0.30f : selected ? Surface*1.6f : Surface,
                current ? 1.0f : 0.8f);
            rectangle({button.bounds.x,button.bounds.y+button.bounds.w-0.004f,button.bounds.z,0.004f},
                current ? Accent : selected ? Muted : Surface*1.5f);
            text(button.label,{button.bounds.x+0.012f,button.bounds.y+0.013f},0.017f,
                current ? glm::vec3(1) : selected ? glm::vec3(0.9f,0.97f,1) : Muted,
                button.bounds.z-0.02f);
            continue;
        }
        const bool primary = button.id == 4 || button.id == 8 || button.id == 9 || button.id == 23 ||
            button.id == 33 || button.id == 34 || button.id == 44 || (button.id >= 20 && button.id <= 22);
        if (routeNode) rectangle(button.bounds+glm::vec4(-0.002f,-0.003f,0.004f,0.006f),
            chosen ? glm::vec3(1,0.68f,0.3f) : visited ? Accent : Muted*0.3f);
        if (!routeNode && !primary) rectangle(button.bounds+glm::vec4(-0.001f,-0.0015f,0.002f,0.003f),
            Muted*(selected && button.enabled ? 0.8f : 0.35f));
        if (primary && button.enabled) {
            rectangle(button.bounds,Accent*(selected ? 0.55f : 0.38f));
            rectangle({button.bounds.x,button.bounds.y+button.bounds.w-0.004f,button.bounds.z,0.004f},Accent);
        } else {
            rectangle(button.bounds,button.enabled && selected ? Accent*0.6f : Surface);
            if (selected) rectangle(button.bounds+glm::vec4(0.001f,0.002f,-0.002f,-0.004f),Panel);
        }
        const bool inventory = button.id >= 100 && button.id < 200;
        if (inventory) UiFont::instance()->drawWeaponIcon(button.id-99,
            {button.bounds.x+0.004f,button.bounds.y+0.002f,0.035f,0.045f});
        text(button.label,{button.bounds.x+(inventory ? 0.047f : 0.012f),
            button.bounds.y+button.bounds.w*0.32f},inventory ? 0.015f : 0.017f,
            visited ? Accent : button.enabled ? glm::vec3(0.90f,0.97f,1) : Muted*0.9f,
            button.bounds.z-(inventory ? 0.055f : 0.024f));
    }
    text(m_pending ? m_pendingTime>3 ? "SERVER RESPONSE DELAYED - WAITING FOR CONFIRMATION"
        : "WAITING FOR SERVER CONFIRMATION..." :
        m_message == resultText(ContractResult::None) ? std::string() : m_message,
        {0.065f,0.825f},0.014f,Accent,0.85f);
    text(summary ? "ENTER NEW RUN   ESC MAIN MENU   TAB HIDE" :
        rewards ? "1 / 2 / 3 CLAIM   LEFT / RIGHT SELECT   ENTER CLAIM   TAB HIDE" :
        m_defense ? "1 / 2 / 3 SELECT   LEFT / RIGHT SELECT   ENTER BUY   N / ESC BACK" :
        m_map ? "ARROWS SELECT NEXT STOP   ENTER CONFIRM   ESC BACK AT BASE   TAB HIDE"
        : m_market ? "UP / DOWN SELECT   ENTER BUY   S SELL   ESC BACK"
        : m_bar ? "ESC BACK TO BASE"
        : m_equipment ? "LEFT / RIGHT MOUNT   UP / DOWN INVENTORY   ENTER FIT   ESC BACK"
        : "A ARMORY   M MARKET   B BAR   H HANGAR   N SHIELDS   TAB HIDE",
        {0.30f,0.93f},0.012f,Muted,0.62f);
    }
    glUseProgram(program);
    glBindVertexArray(array);
    glBindBuffer(GL_ARRAY_BUFFER, buffer);
    glBindTexture(GL_TEXTURE_2D, texture);
    glActiveTexture(activeTexture);
    glBlendFuncSeparate(sourceRgb, destinationRgb, sourceAlpha, destinationAlpha);
    if (depth) glEnable(GL_DEPTH_TEST);
    if (!blend) glDisable(GL_BLEND);
    if (cull) glEnable(GL_CULL_FACE);
}

void StationOutfitter::beforeContextDestroy() {
    m_panel = nullptr; m_wire = nullptr; m_backgroundProgram = nullptr;
    for (auto& background : m_backgrounds) background = nullptr;
    m_buffer = nullptr; m_array = nullptr;
}
