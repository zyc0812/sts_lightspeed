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
#include "game/Neow.h"

namespace py = pybind11;

namespace {

constexpr const char *BRIDGE_PROTOCOL_VERSION = "sts-bridge/1";
constexpr const char *OBSERVATION_SCHEMA_VERSION = "game-ai-rl.observation/1.0";
constexpr const char *ACTION_SCHEMA_VERSION = "game-ai-rl.action/1.0";

enum class BridgeStage {
    INTRO,
    NEOW_OPTIONS,
    POTION_REWARDS,
};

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

const char *potion_id(sts::Potion potion) {
    if (potion <= sts::Potion::EMPTY_POTION_SLOT || potion > sts::Potion::WEAK_POTION) {
        throw std::runtime_error("internal_error: invalid potion reward");
    }
    return sts::potionIds[static_cast<int>(potion)];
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

const char *neow_bonus_id(sts::Neow::Bonus bonus) {
    switch (bonus) {
        case sts::Neow::Bonus::THREE_CARDS: return "THREE_CARDS";
        case sts::Neow::Bonus::ONE_RANDOM_RARE_CARD: return "ONE_RANDOM_RARE_CARD";
        case sts::Neow::Bonus::REMOVE_CARD: return "REMOVE_CARD";
        case sts::Neow::Bonus::UPGRADE_CARD: return "UPGRADE_CARD";
        case sts::Neow::Bonus::TRANSFORM_CARD: return "TRANSFORM_CARD";
        case sts::Neow::Bonus::RANDOM_COLORLESS: return "RANDOM_COLORLESS";
        case sts::Neow::Bonus::THREE_SMALL_POTIONS: return "THREE_SMALL_POTIONS";
        case sts::Neow::Bonus::RANDOM_COMMON_RELIC: return "RANDOM_COMMON_RELIC";
        case sts::Neow::Bonus::TEN_PERCENT_HP_BONUS: return "TEN_PERCENT_HP_BONUS";
        case sts::Neow::Bonus::THREE_ENEMY_KILL: return "THREE_ENEMY_KILL";
        case sts::Neow::Bonus::HUNDRED_GOLD: return "HUNDRED_GOLD";
        case sts::Neow::Bonus::RANDOM_COLORLESS_2: return "RANDOM_COLORLESS_2";
        case sts::Neow::Bonus::REMOVE_TWO: return "REMOVE_TWO";
        case sts::Neow::Bonus::ONE_RARE_RELIC: return "ONE_RARE_RELIC";
        case sts::Neow::Bonus::THREE_RARE_CARDS: return "THREE_RARE_CARDS";
        case sts::Neow::Bonus::TWO_FIFTY_GOLD: return "TWO_FIFTY_GOLD";
        case sts::Neow::Bonus::TRANSFORM_TWO_CARDS: return "TRANSFORM_TWO_CARDS";
        case sts::Neow::Bonus::TWENTY_PERCENT_HP_BONUS: return "TWENTY_PERCENT_HP_BONUS";
        case sts::Neow::Bonus::BOSS_RELIC: return "BOSS_RELIC";
        case sts::Neow::Bonus::INVALID:
            break;
    }
    throw std::runtime_error("internal_error: invalid Neow bonus");
}

const char *neow_drawback_id(sts::Neow::Drawback drawback) {
    switch (drawback) {
        case sts::Neow::Drawback::NONE: return "NONE";
        case sts::Neow::Drawback::TEN_PERCENT_HP_LOSS: return "TEN_PERCENT_HP_LOSS";
        case sts::Neow::Drawback::NO_GOLD: return "NO_GOLD";
        case sts::Neow::Drawback::CURSE: return "CURSE";
        case sts::Neow::Drawback::PERCENT_DAMAGE: return "PERCENT_DAMAGE";
        case sts::Neow::Drawback::LOSE_STARTER_RELIC: return "LOSE_STARTER_RELIC";
        case sts::Neow::Drawback::INVALID:
            break;
    }
    throw std::runtime_error("internal_error: invalid Neow drawback");
}

py::object build_neow_options_screen(const sts::GameContext &context) {
    py::list options;
    for (std::size_t index = 0; index < context.info.neowRewards.size(); ++index) {
        const auto &reward = context.info.neowRewards.at(index);
        const std::string bonus = neow_bonus_id(reward.r);
        const std::string drawback = neow_drawback_id(reward.d);

        py::dict option;
        option["choice_index"] = index;
        option["option_id"] = bonus + ":" + drawback;
        option["bonus_id"] = bonus;
        option["drawback_id"] = drawback;
        option["enabled"] = true;
        options.append(freeze(std::move(option)));
    }

    py::dict screen;
    screen["event_id"] = "NEOW";
    screen["stage"] = "options";
    screen["options"] = tuple_from(options);
    return freeze(std::move(screen));
}

py::tuple build_choose_actions(std::size_t count) {
    py::list actions;
    for (std::size_t index = 0; index < count; ++index) {
        py::dict arguments;
        arguments["choice_index"] = index;

        py::dict action;
        action["action_id"] = "choose:" + std::to_string(index);
        action["kind"] = "choose";
        action["arguments"] = freeze(std::move(arguments));
        actions.append(freeze(std::move(action)));
    }
    return tuple_from(actions);
}

bool is_choose_action(const std::string &action_id, std::size_t count) {
    for (std::size_t index = 0; index < count; ++index) {
        if (action_id == "choose:" + std::to_string(index)) {
            return true;
        }
    }
    return false;
}

bool is_expected_three_potion_reward(const sts::GameContext &context) {
    const auto &rewards = context.info.rewardsContainer;
    if (context.screenState != sts::ScreenState::REWARDS ||
        rewards.potionCount != 3 ||
        rewards.goldRewardCount != 0 ||
        rewards.cardRewardCount != 0 ||
        rewards.relicCount != 0 ||
        rewards.emeraldKey ||
        rewards.sapphireKey) {
        return false;
    }
    for (int index = 0; index < rewards.potionCount; ++index) {
        if (rewards.potions.at(index) == sts::Potion::INVALID ||
            rewards.potions.at(index) == sts::Potion::EMPTY_POTION_SLOT) {
            return false;
        }
    }
    return true;
}

py::object build_potion_reward_screen(const sts::GameContext &context) {
    if (!is_expected_three_potion_reward(context)) {
        throw std::runtime_error("internal_error: unexpected three-potion reward state");
    }

    py::list rewards;
    for (int index = 0; index < context.info.rewardsContainer.potionCount; ++index) {
        py::dict reward;
        reward["choice_index"] = index;
        reward["reward_type"] = "potion";
        reward["potion_id"] = potion_id(context.info.rewardsContainer.potions.at(index));
        reward["can_claim"] = context.potionCount < context.potionCapacity;
        rewards.append(freeze(std::move(reward)));
    }

    py::dict screen;
    screen["source"] = "NEOW";
    screen["rewards"] = tuple_from(rewards);
    screen["can_proceed"] = true;
    return freeze(std::move(screen));
}

py::tuple build_potion_reward_actions(const sts::GameContext &context) {
    py::list actions;
    for (int index = 0; index < context.info.rewardsContainer.potionCount; ++index) {
        py::dict arguments;
        arguments["choice_index"] = index;

        py::dict action;
        action["action_id"] = "choose:" + std::to_string(index);
        action["kind"] = "choose";
        action["arguments"] = freeze(std::move(arguments));
        actions.append(freeze(std::move(action)));
    }

    py::dict proceed;
    proceed["action_id"] = "proceed";
    proceed["kind"] = "proceed";
    proceed["arguments"] = freeze(py::dict());
    actions.append(freeze(std::move(proceed)));
    return tuple_from(actions);
}

bool is_potion_reward_action(const std::string &action_id, std::size_t count) {
    return action_id == "proceed" || is_choose_action(action_id, count);
}

py::object build_decision(
        const sts::GameContext &context,
        BridgeStage stage,
        std::uint64_t step_index) {
    if (context.cc != sts::CharacterClass::IRONCLAD || context.ascension != 0) {
        throw std::runtime_error("internal_error: unsupported run configuration");
    }
    if (stage == BridgeStage::POTION_REWARDS) {
        if (!is_expected_three_potion_reward(context)) {
            throw std::runtime_error("internal_error: expected three-potion reward screen");
        }
    } else if (context.screenState != sts::ScreenState::EVENT_SCREEN ||
               context.curEvent != sts::Event::NEOW) {
        throw std::runtime_error("internal_error: expected Neow event");
    }

    py::dict state;
    state["run"] = build_run(context);
    state["player"] = build_player(context);
    state["deck"] = build_deck(context);
    state["relics"] = build_relics(context);
    state["potions"] = build_potions(context);
    state["map"] = build_map(context);
    switch (stage) {
        case BridgeStage::INTRO:
            state["screen"] = build_intro_screen();
            break;
        case BridgeStage::NEOW_OPTIONS:
            state["screen"] = build_neow_options_screen(context);
            break;
        case BridgeStage::POTION_REWARDS:
            state["screen"] = build_potion_reward_screen(context);
            break;
    }

    py::dict decision;
    decision["bridge_protocol_version"] = BRIDGE_PROTOCOL_VERSION;
    decision["observation_schema_version"] = OBSERVATION_SCHEMA_VERSION;
    decision["action_schema_version"] = ACTION_SCHEMA_VERSION;
    decision["step_index"] = step_index;
    decision["phase"] = stage == BridgeStage::POTION_REWARDS
            ? "combat_reward"
            : "event";
    decision["state"] = freeze(std::move(state));
    decision["legal_actions"] = stage == BridgeStage::POTION_REWARDS
            ? build_potion_reward_actions(context)
            : build_choose_actions(
                    stage == BridgeStage::INTRO ? 1 : context.info.neowRewards.size());
    return freeze(std::move(decision));
}

class BridgeSession {
public:
    py::object reset(const std::string &character, int ascension, std::uint64_t seed_control) {
        require_usable();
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
        auto decision = build_decision(*context, stage_, step_index_);
        context_ = std::move(context);
        return decision;
    }

    py::object current() const {
        require_usable();
        if (!context_) {
            throw std::runtime_error("session_not_reset");
        }
        return build_decision(*context_, stage_, step_index_);
    }

    py::object step(std::uint64_t expected_step_index, const std::string &action_id) {
        require_usable();
        if (!context_) {
            throw std::runtime_error("session_not_reset");
        }
        if (expected_step_index != step_index_) {
            throw std::runtime_error("stale_action: step index does not match current decision");
        }

        if (stage_ == BridgeStage::POTION_REWARDS) {
            if (!is_potion_reward_action(
                    action_id,
                    context_->info.rewardsContainer.potionCount)) {
                throw std::invalid_argument(
                        "unknown_action: action is not legal for current decision");
            }
            throw std::runtime_error(
                    "unsupported_phase: reward claiming is not implemented");
        }

        const std::size_t action_count = stage_ == BridgeStage::INTRO
                ? 1
                : context_->info.neowRewards.size();
        if (!is_choose_action(action_id, action_count)) {
            throw std::invalid_argument("unknown_action: action is not legal for current decision");
        }
        if (stage_ == BridgeStage::INTRO) {
            auto decision = build_decision(
                    *context_, BridgeStage::NEOW_OPTIONS, step_index_ + 1);
            stage_ = BridgeStage::NEOW_OPTIONS;
            ++step_index_;
            return decision;
        }

        if (action_id != "choose:1" ||
            context_->info.neowRewards.at(1).r != sts::Neow::Bonus::THREE_SMALL_POTIONS ||
            context_->info.neowRewards.at(1).d != sts::Neow::Drawback::NONE) {
            throw std::runtime_error(
                    "unsupported_phase: only the reviewed three-potion option is implemented");
        }

        context_->chooseEventOption(1);
        if (!is_expected_three_potion_reward(*context_)) {
            faulted_ = true;
            throw std::runtime_error(
                    "internal_error: three-potion option reached an unexpected state");
        }
        try {
            auto decision = build_decision(
                    *context_, BridgeStage::POTION_REWARDS, step_index_ + 1);
            stage_ = BridgeStage::POTION_REWARDS;
            ++step_index_;
            return decision;
        } catch (...) {
            faulted_ = true;
            throw;
        }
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

    void require_usable() const {
        require_open();
        if (faulted_) {
            throw std::runtime_error("faulted_session");
        }
    }

    std::unique_ptr<sts::GameContext> context_;
    BridgeStage stage_ = BridgeStage::INTRO;
    std::uint64_t step_index_ = 0;
    bool faulted_ = false;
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
            .def("step", &BridgeSession::step,
                 py::arg("expected_step_index"),
                 py::arg("action_id"))
            .def("close", &BridgeSession::close);
}
