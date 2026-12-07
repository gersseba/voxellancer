#pragma once

#include <filesystem>

#include "contractrun.h"
#include "campaign/campaign.h"

// Hosts a ContractRun behind the Campaign interface used by the server.
class ContractsCampaign : public Campaign {
public:
    ContractsCampaign(World& world, const std::vector<EntityId>& players,
        std::filesystem::path checkpoint = {}, bool allowClientShieldShape = false);

    void update() override;
    bool contains(EntityId player) const override;
    void removePlayer(EntityId player) override;
    bool combatActive() const override;
    EntityId controlledActor(EntityId player) const override;
    EntityId viewActor(EntityId player) const override;
    bool isHostile(EntityId actor) const override;
    bool handleAction(EntityId player, const std::uint8_t* packet, std::size_t size,
        std::vector<EntityId>& refresh) override;
    std::vector<std::uint8_t> statusPacket(EntityId player) const override;

private:
    ContractRun m_run;
};
