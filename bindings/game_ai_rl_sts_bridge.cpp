#include <cstdint>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>

#include <pybind11/pybind11.h>

#include "constants/Cards.h"
#include "constants/MonsterEncounters.h"
#include "constants/Potions.h"
#include "constants/Relics.h"
#include "constants/Rooms.h"
#include "game/GameContext.h"

namespace py = pybind11;

namespace {

constexpr const char *BRIDGE_PROTOCOL_VERSION = "sts-bridge/1";
constexpr const char *OBSERVATION_SCHEMA_VERSION = "game-ai-rl.observation/1.0";
constexpr const char *ACTION_SCHEMA_VERSION = "game-ai-rl.action/1.0";

py::object freeze(py::dict value) {
    return py::module_::import("types").attr("MappingProxyType")(std::move(value));
}

py::tuple tuple_from(const py::list &value) {
    return py::tuple(value);
}

const char *relic_id(sts::RelicId id) {
    return sts::relicIds[static_cast<int>(id)];
}

const char *boss_id(sts::MonsterEncounter encounter) {
    return sts::monsterEncounterEnumNames[static_cast<int>(encounter)];
}

py::object build_run(const sts::GameContext &context) {
    py::dict run;
    run["character"] = "IRONCLAD";
    run["ascension"] = context.ascension;
    run["act"] = context.act;
    run["floor"] = context.floorNum;
    run["boss"] = boss_id(context.boss);
    return freeze(std::move(run));
}

py::object build_player(const sts::GameContext &context) {
    py::dict keys;
    keys["ruby"] = context.redKey;
    keys["emerald"] = context.greenKey;
    keys["sapphire"] = context.blueKey;

    py::dict player;
    player["hp"] = context.curHp;
    player["max_hp"] = context.maxHp;
    player["gold"] = context.gold;
    player["keys"] = freeze(std::move(keys));
    return freeze(std::move(player));
}

py::tuple build_deck(const sts::GameContext &context) {
    py::list cards;
    for (const auto &card : context.deck.cards) {
        py::dict item;
        item["id"] = sts::getCardEnumName(card.id);
        item["upgraded"] = card.isUpgraded();
        item["upgrade_count"] = card.getUpgraded();
        cards.append(freeze(std::move(item)));
    }
    return tuple_from(cards);
}

py::tuple build_relics(const sts::GameContext &context) {
    py::list relics;
    for (const auto &relic : context.relics.relics) {
        py::dict item;
        item["id"] = relic_id(relic.id);
        relics.append(freeze(std::move(item)));
    }
    return tuple_from(relics);
}

py::tuple build_potions(const sts::GameContext &context) {
    py::list potions;
    for (int slot = 0; slot < context.potionCapacity; ++slot) {
        const auto potion = context.potions.at(slot);
        const bool occupied = potion != sts::Potion::EMPTY_POTION_SLOT;

        py::dict item;
        item["slot"] = slot;
        if (occupied) {
            item["id"] = sts::getPotionName(potion);
        } else {
            item["id"] = py::none();
        }
        item["can_use"] = false;
        item["can_discard"] = occupied;
        item["requires_target"] = occupied && sts::potionRequiresTarget(potion);
        potions.append(freeze(std::move(item)));
    }
    return tuple_from(potions);
}

bool visible_map_node(const sts::MapNode &node) {
    return node.room != sts::Room::NONE && node.room != sts::Room::INVALID;
}

py::object build_map(const sts::GameContext &context) {
    if (!context.map) {
        throw std::runtime_error("internal_error: missing map");
    }

    py::list nodes;
    py::list edges;
    for (int y = 0; y < 15; ++y) {
        for (int x = 0; x < 7; ++x) {
            const auto &node = context.map->getNode(x, y);
            if (!visible_map_node(node)) {
                continue;
            }

            py::dict node_item;
            node_item["x"] = x;
            node_item["y"] = y;
            node_item["room"] = sts::roomStrings[static_cast<int>(node.room)];
            nodes.append(freeze(std::move(node_item)));

            for (int edge_index = 0; edge_index < node.edgeCount; ++edge_index) {
                const int destination_x = node.edges.at(edge_index);
                if (y + 1 >= 15 || !visible_map_node(context.map->getNode(destination_x, y + 1))) {
                    continue;
                }
                py::dict edge_item;
                edge_item["from_x"] = x;
                edge_item["from_y"] = y;
                edge_item["to_x"] = destination_x;
                edge_item["to_y"] = y + 1;
                edges.append(freeze(std::move(edge_item)));
            }
        }
    }

    py::dict map;
    map["current_node"] = py::none();
    map["visible_nodes"] = tuple_from(nodes);
    map["visible_edges"] = tuple_from(edges);
    return freeze(std::move(map));
}

py::object build_intro_screen() {
    py::dict option;
    option["choice_index"] = 0;
    option["option_id"] = "CONTINUE";
    option["enabled"] = true;

    py::list options;
    options.append(freeze(std::move(option)));

    py::dict screen;
    screen["event_id"] = "NEOW";
    screen["stage"] = "intro";
    screen["options"] = tuple_from(options);
    return freeze(std::move(screen));
}

py::tuple build_intro_actions() {
    py::dict arguments;
    arguments["choice_index"] = 0;

    py::dict action;
    action["action_id"] = "choose:0";
    action["kind"] = "choose";
    action["arguments"] = freeze(std::move(arguments));

    py::list actions;
    actions.append(freeze(std::move(action)));
    return tuple_from(actions);
}

py::object build_intro_decision(const sts::GameContext &context) {
    if (context.screenState != sts::ScreenState::EVENT_SCREEN || context.curEvent != sts::Event::NEOW) {
        throw std::runtime_error("internal_error: expected Neow event");
    }
    if (context.cc != sts::CharacterClass::IRONCLAD || context.ascension != 0) {
        throw std::runtime_error("internal_error: unsupported run configuration");
    }

    py::dict state;
    state["run"] = build_run(context);
    state["player"] = build_player(context);
    state["deck"] = build_deck(context);
    state["relics"] = build_relics(context);
    state["potions"] = build_potions(context);
    state["map"] = build_map(context);
    state["screen"] = build_intro_screen();

    py::dict decision;
    decision["bridge_protocol_version"] = BRIDGE_PROTOCOL_VERSION;
    decision["observation_schema_version"] = OBSERVATION_SCHEMA_VERSION;
    decision["action_schema_version"] = ACTION_SCHEMA_VERSION;
    decision["step_index"] = 0;
    decision["phase"] = "event";
    decision["state"] = freeze(std::move(state));
    decision["legal_actions"] = build_intro_actions();
    return freeze(std::move(decision));
}

class BridgeSession {
public:
    py::object reset(const std::string &character, int ascension, std::uint64_t seed_control) {
        require_open();
        if (context_) {
            throw std::runtime_error("session_already_reset");
        }
        if (character != "IRONCLAD") {
            throw std::invalid_argument("unsupported_character: expected IRONCLAD");
        }
        if (ascension != 0) {
            throw std::invalid_argument("unsupported_ascension: expected 0");
        }

        auto context = std::make_unique<sts::GameContext>(
                sts::CharacterClass::IRONCLAD,
                seed_control,
                ascension);
        auto decision = build_intro_decision(*context);
        context_ = std::move(context);
        return decision;
    }

    py::object current() const {
        require_open();
        if (!context_) {
            throw std::runtime_error("session_not_reset");
        }
        return build_intro_decision(*context_);
    }

    void close() {
        context_.reset();
        closed_ = true;
    }

private:
    void require_open() const {
        if (closed_) {
            throw std::runtime_error("closed_session");
        }
    }

    std::unique_ptr<sts::GameContext> context_;
    bool closed_ = false;
};

}  // namespace

PYBIND11_MODULE(game_ai_rl_sts_bridge, module) {
    module.doc() = "Visible-only Slay the Spire bridge for game-ai-rl";
    module.attr("__all__") = py::make_tuple("BridgeSession");

    py::class_<BridgeSession>(module, "BridgeSession")
            .def(py::init<>())
            .def("reset", &BridgeSession::reset,
                 py::arg("character"),
                 py::arg("ascension"),
                 py::arg("seed_control"))
            .def("current", &BridgeSession::current)
            .def("close", &BridgeSession::close);
}
