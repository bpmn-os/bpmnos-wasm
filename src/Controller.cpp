#include "Controller.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <ranges>
#include <stdexcept>
#include <utility>

namespace BPMNOS::WASM {

Controller::Controller(std::vector<std::unique_ptr<Execution::EventDispatcher>> dispatchers)
  : dispatchers(std::move(dispatchers))
{
  // Every dispatcher speaks until it is silenced, so a composition that switches nothing runs as it always
  // did.
  active.assign(this->dispatchers.size(), true);

  // Find the one queue every enqueue writes into. The cast happens here and never again: the list owns the
  // queue, and the raw pointer is how enqueue reaches it without searching. Its position is kept with it,
  // since it is the one dispatcher that may not be silenced.
  for (std::size_t index = 0; index < this->dispatchers.size(); ++index) {
    if (auto* queue = dynamic_cast<EnqueuedEvents*>(this->dispatchers[index].get())) {
      if (enqueued) {
        throw std::runtime_error("controller composed of several EnqueuedEvents");
      }
      enqueued = queue;
      enqueuedIndex = index;
    }
  }
  if (!enqueued) {
    throw std::runtime_error("controller composed without EnqueuedEvents");
  }

  // A constructed controller is a complete one: its dispatchers are connected to it here rather than when
  // it is connected to an engine, which is called once per run and would append to the same list again.
  for (auto& dispatcher : this->dispatchers) {
    dispatcher->connect(this);
  }
}

Controller::~Controller() = default;

void Controller::notice(const Execution::Observable* observable) {
  // The engine subscribes every controller to the system state and announces each freshly installed one.
  // Caching it here lets the query methods read it without the caller passing it in.
  if (observable->getObservableType() == Execution::Observable::Type::SystemState) {
    systemState = static_cast<const Execution::SystemState*>(observable);
  }
  Execution::Controller::notice(observable);
}

std::vector<std::weak_ptr<const Execution::DecisionRequest>> Controller::getPendingRequests() const {
  std::vector<std::weak_ptr<const Execution::DecisionRequest>> requests;
  if (!systemState) {
    return requests;
  }
  auto add = [&](const auto& list) {
    for (const auto& tuple : list) {
      requests.push_back(std::get<1>(tuple));
    }
  };
  add(systemState->pendingEntryDecisions);
  add(systemState->pendingChoiceDecisions);
  add(systemState->pendingMessageDeliveryDecisions);
  return requests;
}

std::vector<const Model::Choice*> Controller::getChoices(const Execution::DecisionRequest* request) const {
  std::vector<const Model::Choice*> choices;
  const auto* token = request->token;
  if (token->node->represents<BPMN::Process>() || !token->node->extensionElements) {
    return choices;
  }
  auto* extensionElements = token->node->extensionElements->as<Model::ExtensionElements>();
  if (!extensionElements) {
    return choices;
  }
  for (const auto& choice : extensionElements->choices) {
    choices.push_back(choice.get());
  }
  return choices;
}

std::optional<std::tuple<const Model::Attribute*, std::variant<EnumeratedChoice, BoundedChoice>>>
Controller::getChoiceCandidates(
  const Execution::DecisionRequest* request, const std::vector<BPMNOS::number>& selectedValues) const {
  auto choices = getChoices(request);
  if (selectedValues.size() >= choices.size()) {
    return std::nullopt; // every choice has a value, so there is no next one
  }

  // Copied before anything is applied, so that computing an answer cannot write the run. The data is
  // copied by value: SharedData holds references, and copying it would share the referents and make this
  // an act rather than a question. The current time is stamped as Engine::process stamps it before it
  // applies a choice, so that a condition reading the timestamp is evaluated against the value the engine
  // will use rather than the one the token was last noticed at.
  const auto* token = request->token;
  BPMNOS::Status status(token->status);
  BPMNOS::Data data(*token->data);
  if (systemState) {
    status.attributes[Model::ExtensionElements::Index::Timestamp] = systemState->getTime();
  }

  // The choices before the next one are applied in order, exactly as DecisionTask::determineAlternatives
  // applies them, since each is what the one after it is evaluated against.
  for (std::size_t i = 0; i < selectedValues.size(); ++i) {
    choices[i]->attributeRegistry.setValue(choices[i]->attribute, status, data, selectedValues[i]);
  }

  const auto* choice = choices[selectedValues.size()];

  if (!choice->enumeration.empty()) {
    return std::make_tuple(choice->attribute, EnumeratedChoice(choice->getEnumeration(status, data)));
  }

  auto [lower, upper] = choice->getBounds(status, data);

  // The step of an integer or a boolean is implied by its type where the model states none, the choice
  // holding it as one, so that only a decimal may be without a grid.
  // What a discretized choice may take is what the choice itself says it may take. The grid is therefore
  // asked of it rather than computed here from the bounds and the discretizer: a grid computed twice is a
  // grid that can differ, and a caller offered a value the engine does not admit is offered a value the
  // engine will refuse. The bounds are reported unchanged beside the grid, since a caller cannot otherwise
  // tell that a bound is not itself selectable.
  std::optional<double> multipleOf;
  BPMNOS::number lowest = lower;
  BPMNOS::number highest = upper;

  if (choice->multipleOf) {
    auto values = choice->getEnumeration(status, data);
    if (values.empty()) {
      return std::make_tuple(choice->attribute, EnumeratedChoice{}); // the grid holds nothing within the bounds
    }

    lowest = values.front();
    highest = values.back();

    // The step is the discretizer the model states, reported at the precision it was evaluated at, since the
    // grid is counted from zero in that step and not from the value reported as the least.
    if (auto step = choice->multipleOf->execute(status, data); step.has_value()) {
      multipleOf = std::abs(step.value());
    }
  }

  return std::make_tuple(choice->attribute, BoundedChoice{lower, upper, lowest, highest, multipleOf});
}

std::vector<std::weak_ptr<const Execution::Message>> Controller::getMessageCandidates(
  const Execution::DecisionRequest* request) const {
  std::vector<std::weak_ptr<const Execution::Message>> candidates;
  const auto* token = request->token;
  if (!systemState || token->node->represents<BPMN::Process>() || !token->node->extensionElements) {
    return candidates;
  }
  auto* extensionElements = token->node->extensionElements->as<Model::ExtensionElements>();
  if (!extensionElements) {
    return candidates;
  }
  const auto* messageDefinition = extensionElements->getMessageDefinition();
  if (!messageDefinition) {
    return candidates;
  }
  auto recipientHeader = messageDefinition->getRecipientHeader(
    token->getAttributeRegistry(), token->status, *token->data, token->getInstanceId());
  const auto& senders = extensionElements->messageCandidates;
  for (const auto& message : systemState->messages) {
    if (!message || message->state != Execution::Message::State::CREATED) {
      continue;
    }
    if (!std::ranges::contains(senders, message->origin) || !message->matches(recipientHeader)) {
      continue;
    }
    candidates.push_back(message);
  }
  return candidates;
}

std::expected<void, std::string> Controller::enqueueEntryDecision(
  std::weak_ptr<const Execution::DecisionRequest> request, std::optional<BPMNOS::Status> status) {
  auto locked = request.lock();
  if (!locked) {
    return std::unexpected("no matching pending decision");
  }
  enqueued->enqueue(std::make_shared<Execution::EntryEvent>(locked->token, std::move(status)));
  return {};
}

std::expected<void, std::string> Controller::enqueueChoiceDecision(
  std::weak_ptr<const Execution::DecisionRequest> request, std::vector<BPMNOS::number> choices) {
  auto locked = request.lock();
  if (!locked) {
    return std::unexpected("no matching pending decision");
  }
  enqueued->enqueue(std::make_shared<Execution::ChoiceEvent>(locked->token, std::move(choices)));
  return {};
}

std::expected<void, std::string> Controller::enqueueMessageDeliveryDecision(
  std::weak_ptr<const Execution::DecisionRequest> request, std::weak_ptr<const Execution::Message> message) {
  auto lockedRequest = request.lock();
  if (!lockedRequest) {
    return std::unexpected("no matching pending decision");
  }
  auto lockedMessage = message.lock();
  if (!lockedMessage) {
    return std::unexpected("no matching message");
  }
  enqueued->enqueue(
    std::make_shared<Execution::MessageDeliveryEvent>(lockedRequest->token, lockedMessage.get()));
  return {};
}

std::expected<void, std::string> Controller::enqueueClockTickEvent() {
  if (!systemState) {
    return std::unexpected("no system state");
  }
  enqueued->enqueue(std::make_shared<Execution::ClockTickEvent>(systemState));
  return {};
}

std::expected<void, std::string> Controller::enqueueTerminationEvent() {
  enqueued->enqueue(std::make_shared<Execution::TerminationEvent>());
  return {};
}

void Controller::requireIndex(std::size_t index) const {
  if (index >= dispatchers.size()) {
    throw std::runtime_error("controller holds no dispatcher at position " + std::to_string(index));
  }
}

void Controller::activate(std::size_t index) {
  requireIndex(index);
  active[index] = true;
}

void Controller::deactivate(std::size_t index) {
  requireIndex(index);
  if (index == enqueuedIndex) {
    throw std::runtime_error("the queue cannot be silenced");
  }
  active[index] = false;
}

bool Controller::isActive(std::size_t index) const {
  requireIndex(index);
  return active[index];
}

std::shared_ptr<Execution::Event> Controller::dispatchEvent(const Execution::SystemState* systemState) {
  // Compare the composition exactly as the greedy controller compares its own: any event that is not a
  // decision is forwarded immediately, and among the decisions the one of the highest reward is dispatched, a
  // tie going to the dispatcher listed first. The queue is one of the dispatchers and needs no case of its
  // own, an enqueued answer being an event rather than a Decision, so it is forwarded as soon as the walk
  // reaches it.
  std::shared_ptr<Execution::Event> best;
  double bestReward = -std::numeric_limits<double>::infinity();
  for (std::size_t index = 0; index < dispatchers.size(); ++index) {
    if (!active[index]) {
      // silenced: the walk carries past it, exactly as it carries past one that answers nothing
      continue;
    }
    if (auto event = dispatchers[index]->dispatchEvent(systemState)) {
      if (auto decision = std::dynamic_pointer_cast<Execution::Decision>(event)) {
        if (auto reward = decision->reward(); reward.has_value() && (!best || reward.value() > bestReward)) {
          best = event;
          bestReward = reward.value();
        }
      }
      else {
        return event;
      }
    }
  }
  return best;
}

} // namespace BPMNOS::WASM
