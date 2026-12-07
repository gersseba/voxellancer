#include "contractscampaign.h"

#include <stdexcept>

using namespace voxellancer::protocol;

ContractsCampaign::ContractsCampaign(World& world, const std::vector<EntityId>& players,
    std::filesystem::path checkpoint, bool allowClientShieldShape):
    m_run(world, players, std::move(checkpoint), allowClientShieldShape)
{
}

void ContractsCampaign::update() { m_run.update(); }
bool ContractsCampaign::contains(EntityId player) const { return m_run.contains(player); }
void ContractsCampaign::removePlayer(EntityId player) { m_run.removePlayer(player); }
bool ContractsCampaign::combatActive() const { return m_run.inMission(); }
Campaign::EntityId ContractsCampaign::controlledActor(EntityId player) const { return m_run.controlledActor(player); }
Campaign::EntityId ContractsCampaign::viewActor(EntityId player) const { return m_run.viewActor(player); }
bool ContractsCampaign::isHostile(EntityId actor) const { return m_run.isEnemy(actor); }

bool ContractsCampaign::handleAction(EntityId player, const std::uint8_t* packet,
    std::size_t size, std::vector<EntityId>& refresh)
{
    ContractAction action;
    if (decodeContractAction(packet, size, action) != DecodeError::None) return false;
    m_run.act(player, action);
    if (action.kind == ContractActionKind::RepairHull &&
        m_run.status(player).result == ContractResult::Accepted)
        refresh.push_back(m_run.controlledActor(player));
    return true;
}

std::vector<std::uint8_t> ContractsCampaign::statusPacket(EntityId player) const {
    ContractStatusPacket packet{};
    if (!encodeContractStatus(m_run.status(player), packet))
        throw std::logic_error("Invalid authoritative contract status.");
    return {packet.begin(), packet.end()};
}
