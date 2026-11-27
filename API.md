# JavaScript API

Instantiate the module, then use its four classes. A run is composed of them: an `Input` becomes the data
provider an `Engine` draws scenarios from, a `Controller` supplies every event that does not come from the
engine, and a `Monitor` watches. Structured values cross the boundary as JSON strings;
scalars, identifiers, and CSV text cross as native numbers and strings. Instances are C++ objects; call
`delete()` on each when done. The type declarations are in `types/bpmnos.d.ts`.

```js
import createBPMNOS from './bpmnos.mjs';
const module = await createBPMNOS();
```

## Describing a model

`describeModel(descriptionJson: string): string` reports what the engine resolves as it builds a model,
which a caller needs whether or not it runs anything. The description is `{"model": s, "inputs":
{source: content}?}`; the contents of the inputs are required because a model cannot be built without the
content of every input it declares, and are read for nothing else. The answer is

```
{"sequentialPerformers": [{"performer": s, "activities": [s]}],
 "decisions": [{"node": s,
                "choices": [{"attribute": {"id": s, "name": s, "type": s}, "kind": s, "discretized": b}]}]}
```

or `{"error": message}` where the model could not be built. A sequential ad hoc subprocess performs its
children one at a time, and the node that performs them is resolved by walking up from the subprocess to
the first activity carrying a performer named "Sequential", never crossing another sequential ad hoc
subprocess, then to the enclosing process, and failing both the subprocess performs for its own children.
One node may perform for several subprocesses, and its activities are then all of theirs.

Each decision task is reported with the choices it states, in the order it states them and with the
attribute each is of, named by the identifier it is resolved by as well as by its name and its type. A
choice is stated either as an enumeration or as a pair of bounds, which `kind` names as `"enumeration"` or
`"bounds"`, and `discretized` says whether a bounded one has a step, stated by the model or, for an integer or a boolean, implied by the type of its attribute. Which of the two a choice is
was settled when the model was built, so a caller drawing a control for a choice takes it from here rather
than reading the condition again, which would restate the engine's grammar in another language. Nothing
here is evaluated, and what a choice may take is asked of the controller instead, since it depends on the
status, the data and the globals and only an engine standing at the token can answer it.

## Input

Assembles a run's inputs. Its model is built when an Engine is built from it, so one Input builds one
Engine.

- `new Input(bpmnXml: string)` — parse the model.
- `getInputSources(): string` — a JSON array of the sources of the inputs the model declares, its lookup
  tables, matrices and objects.
- `addInputContent(source: string, content: string)` — supply the content of one input by its source, CSV
  for a lookup or a matrix and JSON for an object.
- `setInstance(csv: string)` — supply the instance data.

## Engine

- `new Engine(input: Input, providerJson: string, controller: Controller, monitor: Monitor | null)` —
  `providerJson` is `{"provider": "static"|"expected"|"dynamic"|"stochastic", "seed": n,
  "clockTickDuration": n|"hold"}`, each field optional. `clockTickDuration` is the wall-clock time between
  two clock ticks the data provider enqueues, in milliseconds, zero by default advancing time at once, or
  `"hold"`, the data provider then never advancing time itself. A controller is required, a run without one
  fetching no event; a monitor is not, an unobserved run still reporting through `isAlive`,
  `getCurrentTime`, and `getObjective`.
- `run(scenarioId: number): Promise<void>` — draw the scenario and run from the start until the run is
  terminated. Repeatable without reparsing; with the stochastic provider a different scenario id is a
  different sample.
- `initialize(scenarioId: number)` — draw the scenario and prepare the engine without advancing it. The
  run begins at the scenario's earliest instantiation time and the clock tick that opens it is the first
  record of the stream. `run` is this followed by `resume`.
- `resume(): Promise<void>` — continue the run until it is terminated; a run ended by an enqueued termination
  continues.
- `advance(): Promise<boolean>` — perform a single round: fetch a single event and advance the system state
  as far as it can without fetching the next, a round yielding no event waiting, and resolve to whether the
  run may continue, which it may until it is terminated. A caller that drives the engine itself calls
  `initialize` once and then `advance` until it answers false, and is never more than one event ahead of
  the records it has received.
- `advanceTime(milliseconds: number)` — let the engine advance time whenever it waits, by a clock tick at
  once if the number is zero and otherwise once that wall-clock time has passed since the previous one.
  Used with a data provider holding time, and switchable at any moment of a run.
- `holdTime()` — stop the engine from advancing time, the state of a new engine.
- `isAdvancingTime(): boolean` — whether the engine advances time.
- `setPaused(paused: boolean)`, `isPaused(): boolean` — pause or continue a running run. A paused run
  waits again and again without anything happening, time included, until it is continued, and is neither
  terminated nor ended.
- `isAlive(): boolean` — whether the run is alive, which it is from its beginning until it is terminated; a
  run that waits is alive.
- `getCurrentTime(): number` — the current simulated time.
- `getObjective(): number` — the objective value the run maintains; a live running value, valid at any pause, not only at termination, and zero before the first run. The engine holds the objective in the system state and not as an attribute, so no token entry carries it; a monitor reports every change of it as an `objective` entry, and a caller observing nothing reads it by this call.

## Monitor

- `new Monitor()`.
- `addObserver(observer: (entryJson: string) => void)` — the observer receives every notification, as
  JSON, in the engine's execution order, the moment it is recorded. The monitor keeps no history, so
  attach observers before the run and observe only, never advancing the engine.

Each entry is a single-keyed object naming the notification:

```
{"token": …} | {"event": …} |
{"message": {"origin": s, "state": s, "name": s, "header": {key: value|null}, "content": {…}}} |
{"signal": {"name": s, "content": {…}}} |
{"objective": {"value": v, "change": c}} |
{"entryRequest"|"choiceRequest": …deciding token…} |
{"messageDeliveryRequest": {…deciding token…, "senders": [s], "recipientHeader": {key: value|null}}}
```

A token record renders the token's `status`, `data` and `globals` each as one object keyed by the names of
the attributes, in the order of their declaration. A scalar attribute is rendered as a number, a truth value
or a text, and an undefined value as `null`. An object attribute, an array or a value with fields, is rendered
as JSON: a dimension as an array, fields as an object keyed by their names, and an undefined value within it
as `null`. The content of a message and of a signal is one object of the type the message or signal states,
rendered as JSON in the same way, an object without fields if it states no type. The name of a message is given
beside its header, which holds the sender, the recipient and the parameters the message states, and not in it.

A signal is reported once where it is broadcast, whether it was thrown within the model or raised from
outside it, and whether or not anything receives it. It names no sender, a signal being broadcast without
correlation, so a model that wants the thrower known declares it as part of the content.

A message delivery request carries what the waiting token accepts beside the token itself, because a
caller replaying the entries cannot ask which messages it may receive: that answer changes whenever a
message is created, and the request is not raised again. The criterion does not change while the token
waits, so a caller matches a message against it as the engine does, the message's origin being among the
senders, its header holding the same keys, and the values equal wherever both sides state one.

## Controller

A controller is the dispatchers it is composed of, compared on every fetch as the engine's greedy controller
compares its own. An event that is not a decision is dispatched as soon as the walk reaches it, and among the
decisions the one of the highest reward is dispatched, a tie going to the dispatcher listed first, so that no
kind of decision takes precedence over another. What a dispatcher settles is settled without the caller;
what none of them settles waits for what the caller enqueues, which the queue among them dispatches as events
rather than decisions. Where that queue stands in the list is therefore the precedence of the caller's
decisions, and how much of a run the caller drives is a matter of composition rather than of a mode.

- `new Controller(compositionJson: string)` — `{"evaluator": name?, "dispatchers": [name, …]}`.

A dispatcher is named by its class, or, for the ones a greedy dispatcher drives, by the candidates class
that distinguishes it:

| Name | Dispatches |
| --- | --- |
| `Choices` | the best feasible choices of a decision task, every choice with a step being enumerated and a decimal choice without one bisected |
| `SequentialEntries` | the best feasible entry of a child of a sequential ad hoc subprocess |
| `MessageDeliveries` | the best feasible delivery of a message that is not directly addressed |
| `EnqueuedEvents` | what the caller enqueued and has not expired |

The engine itself enters every activity that is not a child of a sequential ad hoc subprocess, as soon as its
entry restrictions are satisfied, and delivers every message whose sender addresses its recipient or whose
recipient names its sender, so that neither is a decision and no dispatcher is composed for them.

The evaluator is `"GuidedEvaluator"` (the default) or `"LocalEvaluator"`, and every dispatcher that
evaluates shares the one built here. Exactly one `EnqueuedEvents` is required: without it nothing could be
enqueued, and with several the precedence would fall to whichever was found first. No dispatcher advances
time: the data provider does, or the engine when it is let advance time.

The interactive composition is `["EnqueuedEvents"]`: what the engine carries out itself happens, and the
choice, the sequential ad hoc entry and the ambiguous message delivery fall to the caller; with a data
provider holding time, time advances only by an enqueued tick. The greedy composition adds `"Choices"`,
`"SequentialEntries"` and `"MessageDeliveries"`, which are the engine's greedy controller in its order, and
with the engine let advance time a run needs nothing from the caller at all.

- `getPendingDecisions(): string` — `[{"type": "entry"|"choice"|"messageDelivery", "instanceId":
  s, "nodeId": s}]`.
- `getChoiceCandidates(instanceId: string, nodeId: string, selectedValues: string): string` — the next
  choice the decision task waits for, given the values selected so far. `{}` where the request no longer
  stands, `{"complete": true}` where every choice has a value, and otherwise `{"attribute": s,
  "enumeration": [v, …]}` or `{"attribute": s, "lowerBound": n, "upperBound": n, "lowest": n, "highest":
  n, "multipleOf": n?}`, each value in the choice attribute's type. A decision task states its choices in
  order and a later one may depend on the earlier ones, so the candidates are asked for one choice at a
  time, each against the values already selected. A bounded choice is reported twice over: `lowerBound`
  and `upperBound` are the bounds as the condition states them, with strictness and the attribute's type
  already resolved, while `lowest` and `highest` are the least and the greatest value that may be
  selected. They are the choice's own answer, the ends of the values it admits, and not a grid computed a
  second time from the bounds and the step, so what a caller is offered and what the engine accepts are one
  set. Those values are the multiples of `multipleOf` within the bounds, counted from zero. The two pairs
  differ wherever a bound is not itself a multiple, and a caller that offers only the bounds would offer
  values the engine does not admit. Where the model states no discretizer the step is the one the
  attribute's type implies, one for an integer or a boolean and none for a decimal; where there is no
  step, `lowest` and `highest` are the bounds and `multipleOf` is absent.

  Every value is reported in the choice attribute's type, and `multipleOf` is the exception: a step is not
  a value an attribute holds, so it is reported at the precision it was evaluated at rather than rounded to
  what a value may be. A caller computes the values the choice admits as the engine does, by rounding each
  multiple of the step to the precision of a value: for `1 <= x <= 10, 1/3 | x` the step is a third, and
  the values are `1`, `1.333333`, `1.666667` and so on up to `10`. A step rounded first would put every
  multiple a little below the thirds, and further below with each one, so that neither bound was
  selectable although both are.
- `enqueueEntryDecision(json)` — `{"instanceId": s, "nodeId": s, "status":
  {name: value}?}`. The status has the shape in which a token record renders it, so that a status read from
  a record can be changed and given back. A scalar attribute takes a number, a truth value or a text, and
  `null` makes it undefined. An object attribute takes JSON, which is fitted to the attribute as a whole
  assignment is, padded with undefined values at a fixed dimension, refused if longer, and taking the length
  at an open one; `null` makes every value undefined and keeps the lengths. An attribute the status does not
  name keeps its value. A status naming what is not a status attribute of the token, or giving a value its
  attribute cannot take, is rejected with the reason.
- `enqueueChoiceDecision(json)` — `{"instanceId": s, "nodeId": s, "choices": [v, …]}`, one value per
  choice of the decision task, in the order the choices are stated. The values are positional where the
  record of a choice names its attributes, because a decision task is not forbidden to state two choices
  on the same attribute: a named object would merge them and lose a value, which a record being read can
  afford and a decision being made cannot.
- `enqueueMessageDeliveryDecision(json)` — `{"instanceId": s, "nodeId": s, "origin": s, "sender": s}`.
- `enqueueClockTickEvent()` — advance the clock by one in the next round.
- `enqueueTerminationEvent()` — end the run in the next round.
- `activate(index)`, `deactivate(index)`, `isActive(index)` — whether the dispatcher at that position of the
  composition speaks. A silenced one is carried past, so what it would have settled falls to whatever follows
  it, and to the caller where nothing does; one composition thereby serves several ways of running a model,
  turned over between fetches without rebuilding anything. Only dispatching is withheld, so a silenced
  dispatcher goes on observing and is correct the moment it speaks again. The position is the one the
  dispatcher was composed in, and the queue cannot be silenced.

Each `enqueue…` returns `{"queued": true}` or `{"rejected": reason}`. A decision names its token by
instance and node, and a message by its origin and sender; an enqueued decision whose token, request, or
message has expired is silently dropped.

## Driving

A run continues until it is terminated, and the caller acts while the engine waits, which is whenever a
round yields no event. The run is then suspended, so that the caller's code runs: it reads the pending
decisions, asks for the candidates of a choice and enqueues its answer, which the next round processes. This
requires no thread of the caller's own, the module being built with JSPI, WebAssembly JavaScript Promise
Integration, which the host must support, and works with any data
provider.

```js
const input = new module.Input(bpmnXml);
for (const source of JSON.parse(input.getInputSources())) input.addInputContent(source, contents[source]);
input.setInstance(instanceCsv);

const monitor = new module.Monitor();
monitor.addObserver(entryJson => log(JSON.parse(entryJson)));
const controller = new module.Controller(JSON.stringify({
  dispatchers: [ 'EnqueuedEvents' ]
}));
const engine = new module.Engine(
  input, JSON.stringify({ provider: 'static', clockTickDuration: 'hold' }), controller, monitor);

// the run is not awaited here; it ends once nothing is left
const running = engine.run(0);
for (;;) {
  await new Promise(resolve => setTimeout(resolve, 10));
  const pending = JSON.parse(controller.getPendingDecisions());
  if (!engine.isAlive()) break;
  if (!pending.length) continue;
  const d = pending[0];
  const choices = [];
  for (;;) {
    const next = JSON.parse(
      controller.getChoiceCandidates(d.instanceId, d.nodeId, JSON.stringify(choices)));
    if (next.complete || !next.attribute) break;
    choices.push(next.enumeration ? next.enumeration[0] : next.lowest);
  }
  controller.enqueueChoiceDecision(JSON.stringify({ instanceId: d.instanceId, nodeId: d.nodeId, choices }));
}
await running;
```

Composed greedily and with the engine let advance time, `await engine.run(0)` proceeds to completion without
any of this. With time held, `enqueueClockTickEvent` advances it by one, and `enqueueTerminationEvent` ends a
run, which `resume` continues.
