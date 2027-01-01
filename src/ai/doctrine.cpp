#include "doctrine.h"

#include <map>
#include <stdexcept>
#include <string>

#include "property/propertymanager.h"

namespace {
    FlightStyle styleByName(const std::string& name) {
        static const std::map<std::string, FlightStyle> styles{
            {"dogfight", FlightStyle::Dogfight}, {"passes", FlightStyle::Passes}, {"attackrun", FlightStyle::AttackRun},
            {"escort", FlightStyle::Escort}, {"holdrange", FlightStyle::HoldRange}, {"anchor", FlightStyle::Anchor},
            {"runner", FlightStyle::Runner}, {"hauler", FlightStyle::Hauler}};
        const auto found = styles.find(name);
        if (found == styles.end()) throw std::runtime_error("data/ai/doctrines.ini: unknown style '" + name + "'.");
        return found->second;
    }

    // Read on first use into a manager of their own, so neither the startup of the executables nor a reset of the
    // global properties has to know about them.
    std::array<Doctrine, ShipClassCount> loadDoctrines() {
        PropertyManager file;
        file.load("data/ai/doctrines.ini");
        std::array<Doctrine, ShipClassCount> doctrines;
        for (std::size_t i = 0; i < ShipClassCount; ++i) {
            const std::string section = std::string(ShipClassNames[i]) + ".";
            auto& doctrine = doctrines[i];
            doctrine.style = styleByName(file.get<std::string>(section + "style"));
            doctrine.range = file.get<float>(section + "range");
            doctrine.cruise = file.get<float>(section + "cruise");
            doctrine.bank = file.get<float>(section + "bank");
            doctrine.jink = file.get<float>(section + "jink");
            for (std::size_t other = 0; other < ShipClassCount; ++other)
                doctrine.preference[other] = file.get<float>(section + "versus" + ShipClassNames[other], 1.0f);
        }
        return doctrines;
    }

    std::array<PilotProfile, PilotRankCount> loadPilots() {
        PropertyManager file;
        file.load("data/ai/pilots.ini");
        std::array<PilotProfile, PilotRankCount> pilots;
        for (std::size_t i = 0; i < PilotRankCount; ++i) {
            const std::string section = std::string(PilotRankNames[i]) + ".";
            auto& pilot = pilots[i];
            pilot.reaction = file.get<float>(section + "reaction");
            pilot.precision = file.get<float>(section + "precision");
            pilot.judgement = file.get<float>(section + "judgement");
            pilot.discipline = file.get<float>(section + "discipline");
            pilot.breakOff = file.get<float>(section + "breakOff");
            pilot.jink = file.get<float>(section + "jink");
            pilot.pursuit = file.get<float>(section + "pursuit");
            pilot.lead = file.get<float>(section + "lead");
            pilot.tracking = file.get<float>(section + "tracking");
            pilot.accuracy = file.get<float>(section + "accuracy");
        }
        return pilots;
    }
}

const Doctrine& Doctrine::of(ShipClass shipClass) {
    static const auto doctrines = loadDoctrines();
    return doctrines.at(static_cast<std::size_t>(shipClass));
}

const PilotProfile& PilotProfile::of(PilotRank rank) {
    static const auto pilots = loadPilots();
    return pilots.at(static_cast<std::size_t>(rank));
}
