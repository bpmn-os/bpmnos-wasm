# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## Current state

The bridge is four classes in `BPMNOS::WASM`; `src/wasm/Bindings.cpp` is the JSON boundary — the classes
take and return native types, the bindings translate and resolve the caller's identities to native
handles. `types/bpmnos.d.ts` has the signatures and JSON shapes. All four decision kinds, the clock tick,
and one autonomous run are covered by native and WebAssembly tests that pass with no sanitizer finding.

`Input` parses the model once, reports the sources of the inputs it declares through `getInputSources`
(`Model::getInputSources`), and takes the content of each input, its lookup tables, matrices and objects, and
the instance as text. When an `Engine` is built, it builds the model from the tree and the contents of the
inputs by `buildModel`, and the data provider is built from the model and the instance data, its clock tick
duration being a number of milliseconds or `"hold"`.

`Engine` is given the parts a run is made of and assembles nothing: the data provider arrives built, the
controller drives every run, and a monitor, if there is one, observes it. `initialize(scenarioId)` draws a
scenario and prepares a fresh engine without carrying it forward, beginning at the scenario's earliest
instantiation time, so the first record of the stream is the clock tick stating the instant the run begins
at; `advance` performs a single round and answers whether the run continues, which is how a caller drives a
run without ever being further ahead than what it has drawn; `run(scenarioId)` is `initialize` followed by
`resume`, reusing the parse. A run continues until it is terminated, and the caller acts while the engine
waits, which is whenever a round yields no event: the bridge sets the engine's `wait` to the function given
by `setWait`, which in the WebAssembly build calls `emscripten_sleep`, so that with JSPI the run is suspended
and the worker's event loop runs the caller's code, `run`, `resume` and `advance` returning promises. While
`setPaused(true)` holds, the engine waits again and again, so that a run stands still without being
terminated. `isAlive` answers from the end of the run, which is the processing of a termination event;
`getCurrentTime` and `getObjective` follow the execution engine, the last mirroring the system state's own and
reporting the objective the engine maintains as the first global attribute. A controller is required, a run without one
fetching no event; a monitor is not, since an unobserved run still reports through `isAlive`,
`getCurrentTime`, and `getObjective`.

`Monitor` forwards each token, event, message, and decision request to every observer registered with
`addObserver`, serialised through `jsonify`, synchronously in the engine's order, keeping no log. An
observer only observes and is attached before the run.

`Controller` is the dispatchers it is composed of, connected to it when it is constructed and compared on
every fetch as the engine's `GreedyController` compares its own: an event that is not a decision is
forwarded as soon as the walk reaches it, and among the decisions the one of the highest reward is
dispatched, a tie going to the dispatcher listed first. The bridge follows the engine in this and in the
names of the dispatchers, so that its greedy composition decides what the engine's greedy controller decides,
which `competition_test` checks against the engine itself. What a dispatcher settles is settled without the
caller; what none of them settles waits for what the caller enqueues, which `EnqueuedEvents` dispatches as
events rather than decisions, so the position of that queue is the precedence of the caller's decisions. It comes first, ahead of the deciders, so that a termination
ends a run when it is given and an answer is dispatched before anything automatic settles something else.
Exactly one is required, and the constructor refuses a composition with none or with several. The names the
bindings build from are the engine's class names. No dispatcher advances time.

How much of a run the caller drives is neither a mode of the engine nor a second composition: `activate`,
`deactivate` and `isActive` take a dispatcher's position in the composition and say whether it speaks, so one
composition serves both and a run survives the change. Greedy is every dispatcher speaking and the engine
advancing time; interactive is that composition with the three deciders, `Choices`, `SequentialEntries` and
`MessageDeliveries`, silenced and time held. Only dispatching is
withheld — connecting and noticing are untouched — so a silenced dispatcher's candidates go on being built
and invalidated and it answers from an up-to-date set the moment it speaks again. The queue cannot be
silenced, for the reason a composition without one is refused.

The controller exposes `getPendingRequests`, `getChoices` (the choices a decision task states, in order) and
`getChoiceCandidates` (the attribute and the raw numbers or the bounds of the next choice, given the values
already selected), resolves an enqueued delivery to a message through `getMessageCandidates`, and takes a decision
as the request weak pointer and its payload
through `enqueue*`, returning `std::expected`. An enqueued decision is built into an event at once and
dispatched only while `Event::expired()` is false. It names no evaluator: whichever dispatcher evaluates
keeps a share of the one the bindings built. The status an entry decision may carry arrives in the
shape in which a token record renders a status, keyed by attribute name with objects as JSON, and `toStatus`
in `src/Convert.h` builds the engine's `Status` from it and the token's own, so that the caller can do with an
object whatever it can do with a scalar attribute.

What a caller cannot read from the entries it replays is what the model resolves, and `describeModel` in
`src/Structure.cpp` answers it: the sequential performers and the activities each performs, and the decision
tasks with the choices each states, built from the XML and the contents of the inputs the model declares and
nothing of a run. It is deliberately not part of `Input`, which assembles what a run is given rather than
analysing it.

The choices are reported here rather than left to the caller because `Choice::Choice` has already read the
condition. Whether a choice is an enumeration or a pair of bounds, and which attribute it is of, are settled
when the model is built, and a caller reading the condition a second time would restate the engine's grammar
in another language and would be wrong wherever the two readings differed. Nothing about them is evaluated
here: what a choice may take depends on the status, the data and the globals, and is asked of the controller
through `getChoiceCandidates`. The two answers divide as the bridge divides everywhere, the description
saying what the model states and the controller what a pending request may take.

A message delivery request carries, beside the deciding token, the senders that token accepts and the header
it expects. A caller replaying the entries cannot ask which messages a token may receive, since that answer
changes with every message created while the request stands and the request is not raised again; the
criterion does not change, so the caller matches a message against it as the engine does.

The WebAssembly build links into `dist/bpmnos.mjs` and `dist/bpmnos.wasm`. `API.md` documents the
JavaScript API and `types/bpmnos.d.ts` declares it.

## Building and testing

The bridge consumes the engine's amalgamated headers and libraries and never modifies the engine. Both
builds fetch the engine at the head of `main`, which the cache variable `BPMNOS_ENGINE_TAG` names, so that a
build configured again builds against the engine as it is on `main` at that time.

```
cmake -S . -B build
cmake --build build
ctest --test-dir build --output-on-failure
```

The tests read their fixtures from an absolute path passed on the command line, so they do not depend on
the working directory.

## Working with the engine

The engine is treated as fixed and is not to be changed. Everything the bridge needs is reachable
through the engine's public interface, its public system state, and the engine's weak-pointer lifecycle:
tokens, decision requests, and messages each yield a weak pointer, and an event reports through
`Event::expired()` whether it has become stale. Confirm any engine fact against the source under
`../engine` rather than assuming it, and check the BPMN specification where the behaviour is a
specification matter.

A few facts discovered while building the bridge are easy to get wrong. A choice of a decision task is
defined either as an enumeration or as a bounded range, and `getEnumeration` and `getBounds` each assert
unless called for the matching kind, so the bridge discriminates on the choice's `enumeration` member and
returns the raw numbers or the bounds with `multipleOf`; the bindings then render each value in the
attribute's type (`ValueType`), so a string choice reads as its labels through the string registry, not
as indices.

A bounded choice is answered as two pairs rather than one. The bounds the condition states are not in
general values that may be selected, the multiples of the discretizer being counted from zero rather than
from the bound. `BoundedChoice` therefore carries `lowerBound` and `upperBound`, which are the condition's
own after strictness and the attribute's type have been resolved, beside `lowest` and `highest`, which are
the first and the last multiple within them. A caller offers the second pair and may mention the first.
Where the model states no discretizer the type implies one: the choice of an integer or a boolean holds a
step of one, as `Choice::Choice` sets it, and a decimal has nothing implying one and is answered without a
step.

The step is the one thing crossing this boundary that is not rounded to what a value may hold. A value is a
`BPMNOS::number`, a decimal fixed-point number with six places, and the grid the engine admits is the
multiples of the step the model states with each multiple rounded as it is taken — `Choice::getEnumeration`
computes it that way, from the double the expression was evaluated at. A step rounded first computes a
different grid: a third becomes `0.333333`, whose multiples fall a millionth below the thirds and further
below with every multiple, so a range of one to ten in thirds would begin at `1.333332` and end at
`9.99999` and neither bound would be selectable although both are. `BoundedChoice::multipleOf` is therefore
a `double` and the bindings report it as one.

The ends are not computed here at all. `Choice::getEnumeration` is asked, and `lowest` and `highest` are the
first and the last of the values it answers with, so what a caller is offered and what the engine accepts
are one set by construction rather than by two pieces of arithmetic agreeing. Computing the grid a second
time is what produced the range beginning at `1.333332`, and a grid computed twice is a grid that can differ
whenever a rounding or a version does. The test over `DecisionTask_with_fractional_step.bpmn` compares the
answer against `getEnumeration` for that reason.

The choices of one decision task are not independent. `DecisionTask::determineAlternatives` writes each
chosen value into the status through `AttributeRegistry::setValue` before it evaluates the condition of the
next choice, so what a later choice admits is a function of the earlier ones and the candidates can only be
answered for a prefix of values. The bridge copies the status, the data and the globals before applying
anything, the data as `BPMNOS::Values` and not as the `SharedValues` the token holds, since that is a vector
of references and copying it would share the referents and make a question into an act. It stamps the
current time onto the copied status first, as `Engine::process` stamps it before applying a choice, so that
a condition reading the timestamp is evaluated against the value the engine will use.

The bounds a choice reports are moved to the multiples of its discretizer. `Choice::getBounds` has by then
resolved two things that are independent of each other: strictness, by moving a strict bound inward by
`BPMNOS_NUMBER_PRECISION`, so the pair is inclusive whichever of `<` and `<=` the condition wrote; and the
attribute's type, by narrowing the interval to the integers within it for everything but a decimal, so that
`0.5 <= x <= 1.5` on an integer admits only one. Neither is recomputed. What the bridge adds is the move to
the grid, because the values admitted are the multiples of the discretizer counted from zero while a
caller's control counts its steps from the minimum it is given, and the two agree only once that minimum is
itself a multiple. A bounded choice of a decimal stating no discretizer is not asked of `getEnumeration`,
which throws for it; its bounds are reported unmoved instead. The pending decision lists prune expired entries only while traversed, and a built event
self-validates through `Event::expired()`, so the bridge treats the weak pointer, not list membership, as
liveness, and never holds a strong reference that would keep an engine object alive.

Simulated time is advanced by the data provider or, with a data provider holding time, by the bridge. While
time is held, it advances only by what the caller enqueues: a clock tick reaches the queue, is dispatched in
the next round, and moves the current time by one, so a model with a timer reaches its end once the caller
has ticked past the trigger, which the native and WebAssembly timer tests exercise. After `advanceTime`, the
bridge enqueues a clock tick whenever the engine waits, at once or in step with real time, until `holdTime`;
both may be called at any moment of a run, and no tick is enqueued while the run is paused.

## Branching

The `develop` branch is the integration branch. Each independent feature is developed on its own
`feature` branch and merged into `develop` with a merge commit, so that a feature is one revertable
commit in review. Commit only what compiles and passes its test. The engine may not be modified; a
change that genuinely requires one is proposed for approval first, and experimental changes to a
local copy of a dependency belong under a build directory rather than in the engine.

## Relationship to the workbench

The translation of the engine's token vocabulary into an animation or playback log lives in
`bpmnos-workbench`, not here. This repository delivers the engine's own record and the interactive
drive interface; the workbench adapts it. That boundary is deliberate and is kept.
