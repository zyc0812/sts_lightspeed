#include <algorithm>
#include <array>
#include <cstdint>
#include <memory>
#include <stdexcept>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include <pybind11/pybind11.h>

#include "combat/BattleContext.h"
#include "constants/Cards.h"
#include "constants/MonsterEncounters.h"
#include "constants/MonsterIds.h"
#include "constants/MonsterMoves.h"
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
    MAP,
    COMBAT_INITIAL,
    COMBAT_AFTER_STRIKE,
};

constexpr std::array<sts::Potion, 3> EXPECTED_NEOW_POTIONS = {
        sts::Potion::HEART_OF_IRON,
        sts::Potion::FRUIT_JUICE,
        sts::Potion::ELIXIR_POTION,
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

bool potion_usable_outside_combat(sts::Potion potion) {
    return potion == sts::Potion::BLOOD_POTION ||
           potion == sts::Potion::ENTROPIC_BREW ||
           potion == sts::Potion::FRUIT_JUICE;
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

py::object build_player(
        const sts::GameContext &context,
        const sts::BattleContext *battle = nullptr) {
    py::dict keys;
    keys["ruby"] = context.redKey;
    keys["emerald"] = context.greenKey;
    keys["sapphire"] = context.blueKey;

    py::dict player;
    player["hp"] = context.curHp;
    player["max_hp"] = context.maxHp;
    player["gold"] = context.gold;
    player["keys"] = freeze(std::move(keys));
    if (battle != nullptr) {
        player["hp"] = battle->player.curHp;
        player["max_hp"] = battle->player.maxHp;
        player["energy"] = battle->player.energy;
        player["block"] = battle->player.block;
    }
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

py::tuple build_potions(
        const sts::GameContext &context,
        const sts::BattleContext *battle = nullptr) {
    py::list potions;
    const int potion_capacity = battle == nullptr
            ? context.potionCapacity
            : battle->potionCapacity;
    for (int slot = 0; slot < potion_capacity; ++slot) {
        const auto potion = battle == nullptr
                ? context.potions.at(slot)
                : battle->potions.at(slot);
        const bool occupied = potion != sts::Potion::EMPTY_POTION_SLOT;

        py::dict item;
        item["slot"] = slot;
        if (occupied) {
            item["id"] = sts::getPotionName(potion);
        } else {
            item["id"] = py::none();
        }
        item["can_use"] = occupied && (
                battle != nullptr ||
                potion_usable_outside_combat(potion));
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
    if (context.curMapNodeX >= 0 && context.curMapNodeY >= 0) {
        const auto &node = context.map->getNode(
                context.curMapNodeX,
                context.curMapNodeY);
        if (!visible_map_node(node)) {
            throw std::runtime_error("internal_error: current map node is not visible");
        }
        py::dict current_node;
        current_node["x"] = context.curMapNodeX;
        current_node["y"] = context.curMapNodeY;
        current_node["room"] = sts::roomStrings[static_cast<int>(node.room)];
        map["current_node"] = freeze(std::move(current_node));
    } else {
        map["current_node"] = py::none();
    }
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

bool is_expected_potion_reward_lifecycle(const sts::GameContext &context) {
    const auto &rewards = context.info.rewardsContainer;
    if (context.screenState != sts::ScreenState::REWARDS ||
        context.potionCount < 0 ||
        context.potionCount > static_cast<int>(EXPECTED_NEOW_POTIONS.size()) ||
        rewards.potionCount < 0 ||
        context.potionCount + rewards.potionCount !=
                static_cast<int>(EXPECTED_NEOW_POTIONS.size()) ||
        rewards.goldRewardCount != 0 ||
        rewards.cardRewardCount != 0 ||
        rewards.relicCount != 0 ||
        rewards.emeraldKey ||
        rewards.sapphireKey) {
        return false;
    }
    for (int index = 0; index < context.potionCapacity; ++index) {
        const auto expected = index < context.potionCount
                ? EXPECTED_NEOW_POTIONS.at(index)
                : sts::Potion::EMPTY_POTION_SLOT;
        if (context.potions.at(index) != expected) {
            return false;
        }
    }
    for (int index = 0; index < rewards.potionCount; ++index) {
        if (rewards.potions.at(index) !=
                EXPECTED_NEOW_POTIONS.at(context.potionCount + index)) {
            return false;
        }
    }
    return true;
}

py::object build_potion_reward_screen(const sts::GameContext &context) {
    if (!is_expected_potion_reward_lifecycle(context)) {
        throw std::runtime_error("internal_error: unexpected potion reward lifecycle state");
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

void append_simple_action(
        py::list &actions,
        const std::string &action_id,
        const std::string &kind,
        py::dict arguments = py::dict()) {
    py::dict action;
    action["action_id"] = action_id;
    action["kind"] = kind;
    action["arguments"] = freeze(std::move(arguments));
    actions.append(freeze(std::move(action)));
}

void append_potion_actions(py::list &actions, const sts::GameContext &context) {
    for (int slot = 0; slot < context.potionCapacity; ++slot) {
        const auto potion = context.potions.at(slot);
        if (potion == sts::Potion::EMPTY_POTION_SLOT) {
            continue;
        }
        if (potion_usable_outside_combat(potion)) {
            py::dict arguments;
            arguments["potion_index"] = slot;
            append_simple_action(
                    actions,
                    "use_potion:" + std::to_string(slot),
                    "use_potion",
                    std::move(arguments));
        }
        py::dict arguments;
        arguments["potion_index"] = slot;
        append_simple_action(
                actions,
                "discard_potion:" + std::to_string(slot),
                "discard_potion",
                std::move(arguments));
    }
}

py::tuple build_potion_reward_actions(const sts::GameContext &context) {
    py::list actions;
    append_potion_actions(actions, context);
    for (int index = 0; index < context.info.rewardsContainer.potionCount; ++index) {
        py::dict arguments;
        arguments["choice_index"] = index;
        append_simple_action(
                actions,
                "choose:" + std::to_string(index),
                "choose",
                std::move(arguments));
    }
    append_simple_action(actions, "proceed", "proceed");
    return tuple_from(actions);
}

bool is_potion_inventory_action(const sts::GameContext &context, const std::string &action_id) {
    for (int slot = 0; slot < context.potionCapacity; ++slot) {
        const auto potion = context.potions.at(slot);
        if (potion == sts::Potion::EMPTY_POTION_SLOT) {
            continue;
        }
        if (action_id == "discard_potion:" + std::to_string(slot) ||
            (potion_usable_outside_combat(potion) &&
             action_id == "use_potion:" + std::to_string(slot))) {
            return true;
        }
    }
    return false;
}

bool is_potion_reward_action(const sts::GameContext &context, const std::string &action_id) {
    return action_id == "proceed" ||
           is_choose_action(action_id, context.info.rewardsContainer.potionCount) ||
           is_potion_inventory_action(context, action_id);
}

bool is_expected_map_start(const sts::GameContext &context) {
    return context.screenState == sts::ScreenState::MAP_SCREEN &&
           context.curMapNodeX == -1 &&
           context.curMapNodeY == -1 &&
           context.outcome == sts::GameOutcome::UNDECIDED;
}

int map_choice_x(const sts::GameContext &context, std::size_t choice_index) {
    std::size_t current_index = 0;
    for (int x = 0; x < 7; ++x) {
        if (context.map->getNode(x, 0).edgeCount <= 0) {
            continue;
        }
        if (current_index == choice_index) {
            return x;
        }
        ++current_index;
    }
    return -1;
}

py::object build_map_screen(const sts::GameContext &context) {
    if (!is_expected_map_start(context)) {
        throw std::runtime_error("internal_error: expected map start");
    }

    py::list options;
    int choice_index = 0;
    for (int x = 0; x < 7; ++x) {
        const auto &node = context.map->getNode(x, 0);
        if (node.edgeCount <= 0) {
            continue;
        }
        py::dict option;
        option["choice_index"] = choice_index++;
        option["x"] = x;
        option["y"] = 0;
        option["room"] = sts::roomStrings[static_cast<int>(node.room)];
        options.append(freeze(std::move(option)));
    }

    py::dict screen;
    screen["options"] = tuple_from(options);
    return freeze(std::move(screen));
}

std::size_t map_choice_count(const sts::GameContext &context) {
    std::size_t count = 0;
    for (int x = 0; x < 7; ++x) {
        if (context.map->getNode(x, 0).edgeCount > 0) {
            ++count;
        }
    }
    return count;
}

py::tuple build_map_actions(const sts::GameContext &context) {
    py::list actions;
    append_potion_actions(actions, context);
    for (std::size_t index = 0; index < map_choice_count(context); ++index) {
        py::dict arguments;
        arguments["choice_index"] = index;
        append_simple_action(
                actions,
                "choose:" + std::to_string(index),
                "choose",
                std::move(arguments));
    }
    append_simple_action(actions, "return", "return");
    return tuple_from(actions);
}

bool is_map_action(const sts::GameContext &context, const std::string &action_id) {
    return action_id == "return" ||
           is_choose_action(action_id, map_choice_count(context)) ||
           is_potion_inventory_action(context, action_id);
}

bool has_expected_reviewed_potions(const sts::GameContext &context) {
    if (context.potionCount != static_cast<int>(EXPECTED_NEOW_POTIONS.size()) ||
        context.potionCapacity != static_cast<int>(EXPECTED_NEOW_POTIONS.size())) {
        return false;
    }
    for (std::size_t index = 0; index < EXPECTED_NEOW_POTIONS.size(); ++index) {
        if (context.potions.at(index) != EXPECTED_NEOW_POTIONS.at(index)) {
            return false;
        }
    }
    return true;
}

bool is_expected_reviewed_map_route(const sts::GameContext &context) {
    return is_expected_map_start(context) &&
           context.act == 1 &&
           context.floorNum == 0 &&
           context.seed == 1 &&
           has_expected_reviewed_potions(context) &&
           map_choice_count(context) == 2 &&
           map_choice_x(context, 0) == 1 &&
           map_choice_x(context, 1) == 3 &&
           context.map->getNode(1, 0).room == sts::Room::MONSTER &&
           context.map->getNode(3, 0).room == sts::Room::MONSTER;
}

bool is_expected_first_combat_context(const sts::GameContext &context) {
    return context.screenState == sts::ScreenState::BATTLE &&
           context.outcome == sts::GameOutcome::UNDECIDED &&
           context.act == 1 &&
           context.floorNum == 1 &&
           context.curMapNodeX == 1 &&
           context.curMapNodeY == 0 &&
           context.curRoom == sts::Room::MONSTER &&
           context.info.encounter == sts::MonsterEncounter::CULTIST &&
           has_expected_reviewed_potions(context);
}

int expected_starter_card_cost(sts::CardId id) {
    switch (id) {
        case sts::CardId::STRIKE_RED:
        case sts::CardId::DEFEND_RED:
            return 1;
        case sts::CardId::BASH:
            return 2;
        default:
            return -1;
    }
}

bool is_expected_base_starter_card(const sts::CardInstance &card) {
    const int expected_cost = expected_starter_card_cost(card.id);
    return expected_cost >= 0 &&
           !card.isUpgraded() &&
           card.cost == expected_cost &&
           card.costForTurn == expected_cost;
}

template<std::size_t N>
bool hand_has_exact_ids(
        const sts::BattleContext &battle,
        const std::array<sts::CardId, N> &expected) {
    if (battle.cards.cardsInHand != static_cast<int>(expected.size())) {
        return false;
    }
    for (std::size_t index = 0; index < expected.size(); ++index) {
        const auto &card = battle.cards.hand.at(index);
        if (card.id != expected.at(index) ||
            !is_expected_base_starter_card(card)) {
            return false;
        }
    }
    return true;
}

template<typename Container>
bool pile_has_exact_counts(
        const Container &pile,
        int strike_count,
        int defend_count,
        int bash_count) {
    int actual_strikes = 0;
    int actual_defends = 0;
    int actual_bashes = 0;
    for (const auto &card : pile) {
        if (!is_expected_base_starter_card(card)) {
            return false;
        }
        if (card.id == sts::CardId::STRIKE_RED) {
            ++actual_strikes;
        } else if (card.id == sts::CardId::DEFEND_RED) {
            ++actual_defends;
        } else if (card.id == sts::CardId::BASH) {
            ++actual_bashes;
        } else {
            return false;
        }
    }
    return actual_strikes == strike_count &&
           actual_defends == defend_count &&
           actual_bashes == bash_count &&
           static_cast<int>(pile.size()) ==
                   strike_count + defend_count + bash_count;
}

bool battle_has_expected_reviewed_potions(const sts::BattleContext &battle) {
    if (battle.potionCount != static_cast<int>(EXPECTED_NEOW_POTIONS.size()) ||
        battle.potionCapacity != static_cast<int>(EXPECTED_NEOW_POTIONS.size())) {
        return false;
    }
    for (std::size_t index = 0; index < EXPECTED_NEOW_POTIONS.size(); ++index) {
        if (battle.potions.at(index) != EXPECTED_NEOW_POTIONS.at(index)) {
            return false;
        }
    }
    return true;
}

bool is_expected_common_first_combat_decision(
        const sts::GameContext &context,
        const sts::BattleContext &battle) {
    return is_expected_first_combat_context(context) &&
           battle.floorNum == context.floorNum &&
           battle.encounter == sts::MonsterEncounter::CULTIST &&
           battle.outcome == sts::Outcome::UNDECIDED &&
           battle.inputState == sts::InputState::PLAYER_NORMAL &&
           !battle.isBattleOver &&
           battle.turn == 0 &&
           battle.getMonsterTurnNumber() == 1 &&
           battle.player.curHp == context.curHp &&
           battle.player.maxHp == context.maxHp &&
           battle.player.block == 0 &&
           battle_has_expected_reviewed_potions(battle) &&
           battle.monsters.monsterCount == 1 &&
           battle.monsters.monstersAlive == 1 &&
           battle.monsters.arr.at(0).id == sts::MonsterId::CULTIST &&
           battle.monsters.arr.at(0).maxHp == 51 &&
           battle.monsters.arr.at(0).moveHistory[0] ==
                   sts::MonsterMoveId::CULTIST_INCANTATION &&
           battle.monsters.arr.at(0).block == 0 &&
           battle.monsters.arr.at(0).isTargetable();
}

bool is_expected_initial_combat_decision(
        const sts::GameContext &context,
        const sts::BattleContext &battle) {
    constexpr std::array<sts::CardId, 5> EXPECTED_HAND = {
            sts::CardId::STRIKE_RED,
            sts::CardId::STRIKE_RED,
            sts::CardId::BASH,
            sts::CardId::DEFEND_RED,
            sts::CardId::DEFEND_RED,
    };
    return is_expected_common_first_combat_decision(context, battle) &&
           battle.player.energy == 3 &&
           battle.player.cardsPlayedThisTurn == 0 &&
           battle.monsters.arr.at(0).curHp == 51 &&
           hand_has_exact_ids(battle, EXPECTED_HAND) &&
           pile_has_exact_counts(battle.cards.drawPile, 3, 2, 0) &&
           battle.cards.discardPile.empty() &&
           battle.cards.exhaustPile.empty() &&
           battle.actionQueue.size == 0 &&
           battle.cardQueue.isEmpty();
}

bool is_expected_post_strike_combat_decision(
        const sts::GameContext &context,
        const sts::BattleContext &battle) {
    constexpr std::array<sts::CardId, 4> EXPECTED_HAND = {
            sts::CardId::STRIKE_RED,
            sts::CardId::BASH,
            sts::CardId::DEFEND_RED,
            sts::CardId::DEFEND_RED,
    };
    return is_expected_common_first_combat_decision(context, battle) &&
           battle.player.energy == 2 &&
           battle.player.cardsPlayedThisTurn == 1 &&
           battle.monsters.arr.at(0).curHp == 45 &&
           hand_has_exact_ids(battle, EXPECTED_HAND) &&
           pile_has_exact_counts(battle.cards.drawPile, 3, 2, 0) &&
           pile_has_exact_counts(battle.cards.discardPile, 1, 0, 0) &&
           battle.cards.exhaustPile.empty() &&
           battle.actionQueue.size == 0 &&
           battle.cardQueue.isEmpty();
}

py::object build_combat_card(
        const sts::CardInstance &card,
        const sts::BattleContext *battle = nullptr) {
    py::dict item;
    item["id"] = sts::getCardEnumName(card.id);
    item["upgraded"] = card.isUpgraded();
    item["upgrade_count"] = card.getUpgradeCount();
    item["cost"] = card.costForTurn;
    item["has_target"] = card.requiresTarget();
    if (battle != nullptr) {
        item["is_playable"] = card.canUseOnAnyTarget(*battle);
    }
    return freeze(std::move(item));
}

py::tuple build_hand(const sts::BattleContext &battle) {
    py::list hand;
    for (int index = 0; index < battle.cards.cardsInHand; ++index) {
        hand.append(build_combat_card(battle.cards.hand.at(index), &battle));
    }
    return tuple_from(hand);
}

template<typename Container>
py::tuple build_card_pile(const Container &pile, bool sort_hidden_order) {
    std::vector<const sts::CardInstance *> cards;
    cards.reserve(pile.size());
    for (const auto &card : pile) {
        cards.push_back(&card);
    }
    if (sort_hidden_order) {
        std::sort(cards.begin(), cards.end(), [](const auto *left, const auto *right) {
            return std::tie(
                           left->id,
                           left->upgraded,
                           left->costForTurn,
                           left->cost) <
                   std::tie(
                           right->id,
                           right->upgraded,
                           right->costForTurn,
                           right->cost);
        });
    }

    py::list items;
    for (const auto *card : cards) {
        items.append(build_combat_card(*card));
    }
    return tuple_from(items);
}

py::object build_combat_screen(const sts::BattleContext &battle) {
    py::dict player;
    player["hp"] = battle.player.curHp;
    player["max_hp"] = battle.player.maxHp;
    player["energy"] = battle.player.energy;
    player["block"] = battle.player.block;

    py::list monsters;
    for (int index = 0; index < battle.monsters.monsterCount; ++index) {
        const auto &monster = battle.monsters.arr.at(index);
        const auto damage = monster.getMoveBaseDamage(battle);
        py::dict item;
        item["monster_index"] = index;
        item["id"] = sts::monsterIdStrings[static_cast<int>(monster.id)];
        item["hp"] = monster.curHp;
        item["max_hp"] = monster.maxHp;
        item["block"] = monster.block;
        item["is_gone"] = monster.isDeadOrEscaped();
        item["half_dead"] = monster.isHalfDead();
        item["targetable"] = monster.isTargetable();
        item["intent_id"] = sts::monsterMoveStrings[
                static_cast<int>(monster.moveHistory[0])];
        if (monster.isAttacking()) {
            item["base_damage"] = damage.damage;
            item["adjusted_damage"] = monster.calculateDamageToPlayer(
                    battle,
                    damage.damage);
            item["attack_count"] = damage.attackCount;
        } else {
            item["base_damage"] = py::none();
            item["adjusted_damage"] = py::none();
            item["attack_count"] = py::none();
        }
        monsters.append(freeze(std::move(item)));
    }

    py::dict screen;
    screen["encounter_id"] = sts::monsterEncounterEnumNames[
            static_cast<int>(battle.encounter)];
    screen["turn"] = battle.getMonsterTurnNumber();
    screen["player"] = freeze(std::move(player));
    screen["monsters"] = tuple_from(monsters);
    screen["hand"] = build_hand(battle);
    screen["draw_pile"] = build_card_pile(battle.cards.drawPile, true);
    screen["discard_pile"] = build_card_pile(battle.cards.discardPile, false);
    screen["exhaust_pile"] = build_card_pile(battle.cards.exhaustPile, false);
    return freeze(std::move(screen));
}

void append_combat_card_actions(
        py::list &actions,
        const sts::BattleContext &battle) {
    for (int card_index = 0; card_index < battle.cards.cardsInHand; ++card_index) {
        const auto &card = battle.cards.hand.at(card_index);
        if (card.requiresTarget()) {
            for (int target_index = 0;
                 target_index < battle.monsters.monsterCount;
                 ++target_index) {
                if (!card.canUse(battle, target_index, false)) {
                    continue;
                }
                py::dict arguments;
                arguments["card_index"] = card_index;
                arguments["target_index"] = target_index;
                append_simple_action(
                        actions,
                        "play:" + std::to_string(card_index) +
                                ":target:" + std::to_string(target_index),
                        "play_card",
                        std::move(arguments));
            }
        } else if (card.canUse(battle, 0, false)) {
            py::dict arguments;
            arguments["card_index"] = card_index;
            append_simple_action(
                    actions,
                    "play:" + std::to_string(card_index),
                    "play_card",
                    std::move(arguments));
        }
    }
}

void append_combat_potion_actions(
        py::list &actions,
        const sts::BattleContext &battle) {
    for (int slot = 0; slot < battle.potionCapacity; ++slot) {
        const auto potion = battle.potions.at(slot);
        if (potion == sts::Potion::EMPTY_POTION_SLOT) {
            continue;
        }
        if (sts::potionRequiresTarget(potion)) {
            for (int target_index = 0;
                 target_index < battle.monsters.monsterCount;
                 ++target_index) {
                if (!battle.monsters.arr.at(target_index).isTargetable()) {
                    continue;
                }
                py::dict arguments;
                arguments["potion_index"] = slot;
                arguments["target_index"] = target_index;
                append_simple_action(
                        actions,
                        "use_potion:" + std::to_string(slot) +
                                ":target:" + std::to_string(target_index),
                        "use_potion",
                        std::move(arguments));
            }
        } else {
            py::dict arguments;
            arguments["potion_index"] = slot;
            append_simple_action(
                    actions,
                    "use_potion:" + std::to_string(slot),
                    "use_potion",
                    std::move(arguments));
        }
        py::dict arguments;
        arguments["potion_index"] = slot;
        append_simple_action(
                actions,
                "discard_potion:" + std::to_string(slot),
                "discard_potion",
                std::move(arguments));
    }
}

py::tuple build_combat_actions(const sts::BattleContext &battle) {
    py::list actions;
    append_combat_card_actions(actions, battle);
    if (battle.inputState == sts::InputState::PLAYER_NORMAL) {
        append_simple_action(actions, "end_turn", "end_turn");
        append_combat_potion_actions(actions, battle);
    }
    return tuple_from(actions);
}

bool is_combat_action(
        const sts::BattleContext &battle,
        const std::string &action_id) {
    const auto actions = build_combat_actions(battle);
    for (const auto &item : actions) {
        if (py::cast<std::string>(item.attr("__getitem__")("action_id")) == action_id) {
            return true;
        }
    }
    return false;
}

py::object build_decision(
        const sts::GameContext &context,
        BridgeStage stage,
        std::uint64_t step_index,
        const sts::BattleContext *battle = nullptr) {
    if (context.cc != sts::CharacterClass::IRONCLAD || context.ascension != 0) {
        throw std::runtime_error("internal_error: unsupported run configuration");
    }
    if (stage == BridgeStage::POTION_REWARDS) {
        if (!is_expected_potion_reward_lifecycle(context)) {
            throw std::runtime_error("internal_error: unexpected potion reward lifecycle state");
        }
    } else if (stage == BridgeStage::MAP) {
        if (!is_expected_map_start(context)) {
            throw std::runtime_error("internal_error: expected map start");
        }
    } else if (stage == BridgeStage::COMBAT_INITIAL) {
        if (battle == nullptr ||
            !is_expected_initial_combat_decision(context, *battle)) {
            throw std::runtime_error("internal_error: expected first combat decision");
        }
    } else if (stage == BridgeStage::COMBAT_AFTER_STRIKE) {
        if (battle == nullptr ||
            !is_expected_post_strike_combat_decision(context, *battle)) {
            throw std::runtime_error("internal_error: expected post-strike combat decision");
        }
    } else if (context.screenState != sts::ScreenState::EVENT_SCREEN ||
               context.curEvent != sts::Event::NEOW) {
        throw std::runtime_error("internal_error: expected Neow event");
    }

    py::dict state;
    state["run"] = build_run(context);
    state["player"] = build_player(context, battle);
    state["deck"] = build_deck(context);
    state["relics"] = build_relics(context);
    state["potions"] = build_potions(context, battle);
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
        case BridgeStage::MAP:
            state["screen"] = build_map_screen(context);
            break;
        case BridgeStage::COMBAT_INITIAL:
        case BridgeStage::COMBAT_AFTER_STRIKE:
            state["screen"] = build_combat_screen(*battle);
            break;
    }

    py::dict decision;
    decision["bridge_protocol_version"] = BRIDGE_PROTOCOL_VERSION;
    decision["observation_schema_version"] = OBSERVATION_SCHEMA_VERSION;
    decision["action_schema_version"] = ACTION_SCHEMA_VERSION;
    decision["step_index"] = step_index;
    decision["phase"] = stage == BridgeStage::POTION_REWARDS
            ? "combat_reward"
            : stage == BridgeStage::MAP
                    ? "map"
                    : stage == BridgeStage::COMBAT_INITIAL ||
                              stage == BridgeStage::COMBAT_AFTER_STRIKE
                            ? "combat"
                            : "event";
    decision["state"] = freeze(std::move(state));
    if (stage == BridgeStage::POTION_REWARDS) {
        decision["legal_actions"] = build_potion_reward_actions(context);
    } else if (stage == BridgeStage::MAP) {
        decision["legal_actions"] = build_map_actions(context);
    } else if (stage == BridgeStage::COMBAT_INITIAL ||
               stage == BridgeStage::COMBAT_AFTER_STRIKE) {
        decision["legal_actions"] = build_combat_actions(*battle);
    } else {
        decision["legal_actions"] = build_choose_actions(
                stage == BridgeStage::INTRO ? 1 : context.info.neowRewards.size());
    }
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
        return build_decision(*context_, stage_, step_index_, battle_.get());
    }

    py::object step(std::uint64_t expected_step_index, const std::string &action_id) {
        require_usable();
        if (!context_) {
            throw std::runtime_error("session_not_reset");
        }
        if (expected_step_index != step_index_) {
            throw std::runtime_error("stale_action: step index does not match current decision");
        }

        if (stage_ == BridgeStage::COMBAT_INITIAL ||
            stage_ == BridgeStage::COMBAT_AFTER_STRIKE) {
            if (!is_combat_action(*battle_, action_id)) {
                throw std::invalid_argument(
                        "unknown_action: action is not legal for current decision");
            }
            if (stage_ != BridgeStage::COMBAT_INITIAL ||
                action_id != "play:0:target:0") {
                throw std::runtime_error(
                        "unsupported_phase: only the reviewed first Strike is implemented");
            }
            if (!is_expected_initial_combat_decision(*context_, *battle_)) {
                faulted_ = true;
                throw std::runtime_error(
                        "internal_error: reviewed Strike precondition failed");
            }
            try {
                const sts::CardQueueItem item(
                        battle_->cards.hand.at(0),
                        0,
                        battle_->player.energy);
                battle_->addToBotCard(item);
                battle_->setState(sts::InputState::EXECUTING_ACTIONS);
                battle_->executeActions();
                if (!is_expected_post_strike_combat_decision(
                            *context_,
                            *battle_)) {
                    faulted_ = true;
                    throw std::runtime_error(
                            "no_state_advance: reviewed Strike reached an unexpected decision");
                }
                auto decision = build_decision(
                        *context_,
                        BridgeStage::COMBAT_AFTER_STRIKE,
                        step_index_ + 1,
                        battle_.get());
                stage_ = BridgeStage::COMBAT_AFTER_STRIKE;
                ++step_index_;
                return decision;
            } catch (...) {
                faulted_ = true;
                throw;
            }
        }

        if (stage_ == BridgeStage::POTION_REWARDS) {
            if (!is_potion_reward_action(*context_, action_id)) {
                throw std::invalid_argument(
                        "unknown_action: action is not legal for current decision");
            }
            if (is_potion_inventory_action(*context_, action_id)) {
                throw std::runtime_error(
                        "unsupported_phase: potion inventory actions are not implemented");
            }
            if (action_id == "proceed") {
                if (context_->info.rewardsContainer.potionCount != 0 ||
                    context_->potionCount !=
                            static_cast<int>(EXPECTED_NEOW_POTIONS.size())) {
                    throw std::invalid_argument(
                            "invalid_action: collect all reviewed potion rewards before proceeding");
                }
                context_->regainControl();
                if (!is_expected_map_start(*context_)) {
                    faulted_ = true;
                    throw std::runtime_error(
                            "internal_error: reward completion did not reach map start");
                }
                return finish_mutating_step(BridgeStage::MAP);
            }
            if (action_id != "choose:0") {
                throw std::runtime_error(
                        "unsupported_phase: only the reviewed current reward index is implemented");
            }

            auto &rewards = context_->info.rewardsContainer;
            const auto potion = rewards.potions.at(0);
            const int previous_potion_count = context_->potionCount;
            context_->obtainPotion(potion);
            if (context_->potionCount != previous_potion_count + 1) {
                faulted_ = true;
                throw std::runtime_error(
                        "internal_error: reviewed potion reward was not obtained");
            }
            rewards.removePotionReward(0);
            if (!is_expected_potion_reward_lifecycle(*context_)) {
                faulted_ = true;
                throw std::runtime_error(
                        "internal_error: potion reward lifecycle invariant failed");
            }
            return finish_mutating_step(BridgeStage::POTION_REWARDS);
        }

        if (stage_ == BridgeStage::MAP) {
            if (!is_map_action(*context_, action_id)) {
                throw std::invalid_argument(
                        "unknown_action: action is not legal for current decision");
            }
            if (action_id != "choose:0" ||
                !is_expected_reviewed_map_route(*context_)) {
                throw std::runtime_error(
                        "unsupported_phase: only the reviewed first map route is implemented");
            }
            context_->transitionToMapNode(1);
            if (!is_expected_first_combat_context(*context_)) {
                faulted_ = true;
                throw std::runtime_error(
                        "internal_error: reviewed map route did not reach first combat");
            }
            auto battle = std::make_unique<sts::BattleContext>();
            battle->init(*context_);
            if (!is_expected_initial_combat_decision(*context_, *battle)) {
                faulted_ = true;
                throw std::runtime_error(
                        "internal_error: first combat did not reach a reviewed decision");
            }
            try {
                auto decision = build_decision(
                        *context_,
                        BridgeStage::COMBAT_INITIAL,
                        step_index_ + 1,
                        battle.get());
                battle_ = std::move(battle);
                stage_ = BridgeStage::COMBAT_INITIAL;
                ++step_index_;
                return decision;
            } catch (...) {
                faulted_ = true;
                throw;
            }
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
        if (!is_expected_potion_reward_lifecycle(*context_)) {
            faulted_ = true;
            throw std::runtime_error(
                    "internal_error: three-potion option reached an unexpected state");
        }
        return finish_mutating_step(BridgeStage::POTION_REWARDS);
    }

    void close() {
        battle_.reset();
        context_.reset();
        closed_ = true;
    }

private:
    py::object finish_mutating_step(BridgeStage next_stage) {
        try {
            auto decision = build_decision(*context_, next_stage, step_index_ + 1);
            stage_ = next_stage;
            ++step_index_;
            return decision;
        } catch (...) {
            faulted_ = true;
            throw;
        }
    }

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
    std::unique_ptr<sts::BattleContext> battle_;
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
