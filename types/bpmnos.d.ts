// Type declarations for the bpmnos-wasm module.
//
// The module exposes four classes bound through embind: Input, Engine, Controller, and Monitor. Every
// value that the engine expresses as JSON crosses the boundary as a JSON string, so each method below
// that carries JSON takes or returns a string that the caller parses or produces. The JSON shapes are
// described in the project README and roadmap. Instances are C++ objects; call delete on them when
// finished to release their memory.

export interface Input {
  /**
   * Return a JSON array string of the sources of the inputs the model declares, its lookup tables,
   * matrices and objects (the keys to supply to addInputContent), so a caller can prompt for exactly those.
   */
  getInputSources(): string;
  /** Provide the content of one input by its source: CSV for a lookup or a matrix, JSON for an object. */
  addInputContent(source: string, content: string): void;
  /** Provide the instance CSV. */
  setInstance(csv: string): void;
  delete(): void;
}

export interface Engine {
  /**
   * Draw the named scenario and run from the beginning, mirroring the execution engine's run. A
   * stochastic provider samples the base seed plus this index, so a different scenario id is a
   * different sample of the same model. The run continues until it is terminated, and the caller acts
   * while the engine waits, the run then being suspended.
   */
  run(scenarioId: number): Promise<void>;
  /**
   * Draw the named scenario and prepare a new engine without advancing it, mirroring the execution
   * engine's initialize. The run begins at the scenario's earliest instantiation time, and the clock
   * tick that opens it is the first record of the stream. Call this once and then advance repeatedly to
   * drive the engine yourself; run is this followed by resume.
   */
  initialize(scenarioId: number): void;
  /**
   * Continue a run, mirroring the execution engine's resume, until it is terminated; a run ended by an
   * enqueued termination continues.
   */
  resume(): Promise<void>;
  /**
   * Perform a single round, mirroring the execution engine's advance. One call fetches a single event and
   * advances the system state as far as it can without fetching the next, so a caller is never more than
   * one event ahead of the records it has received; a round yielding no event waits.
   *
   * @returns True while the run may continue, false once it is terminated.
   */
  advance(): Promise<boolean>;
  /**
   * Let the engine advance time whenever it waits, by a clock tick at once if the number is zero and
   * otherwise once that wall-clock time has passed since the previous one. Used with a data provider
   * holding time, and switchable at any moment of a run.
   */
  advanceTime(milliseconds: number): void;
  /** Stop the engine from advancing time, the state of a new engine. */
  holdTime(): void;
  /** Report whether the engine advances time. */
  isAdvancingTime(): boolean;
  /**
   * Pause or continue a running run. A paused run waits again and again without anything happening, time
   * included, until it is continued, and is neither terminated nor ended.
   */
  setPaused(paused: boolean): void;
  /** Report whether the run is paused. */
  isPaused(): boolean;
  /** Report whether the run is alive, which it is from its beginning until it is terminated. */
  isAlive(): boolean;
  /** Report the current simulated time. */
  getCurrentTime(): number;
  /**
   * Report the objective value the run maintains, mirroring the system state's getObjective. It is a
   * live running value, valid at any pause, not only at termination, and zero before the first run.
   * The engine holds the objective in the system state and not as an attribute, so no token entry a
   * monitor forwards carries it.
   */
  getObjective(): number;
  delete(): void;
}

export interface Monitor {
  /**
   * Register an observer invoked with each entry, as a JSON string, the moment it is recorded. Every
   * registered observer receives every entry, in the engine's execution order, so a caller attaches one
   * per module that needs the stream. The monitor keeps no history, so an observer attached after a run
   * begins misses the entries before it. The observer runs during the run, as the engine records each
   * entry.
   * Each entry is a single {"token"|"event"|"message"|"signal"|"objective"|"entryRequest"|"choiceRequest"|
   * "messageDeliveryRequest": payload}; a decision request carries the deciding token, and
   * a message delivery request carries with it the senders the token accepts and the header it expects, so
   * that a caller replaying the entries matches a message against it rather than asking the engine. A
   * message is reported as {"origin":s,"state":s,"name":s,"header":{key: value|null},"content":{…}}, its
   * name beside the header rather than in it. A signal is reported once where it is broadcast, whether or
   * not anything receives it, and names no sender: {"name":s,"content":{…}}. The content of a message and
   * of a signal is one object of the type it states, rendered as JSON. The objective is reported whenever
   * it changes, with its new value and the change: {"value":v,"change":c}.
   */
  addObserver(observer: (entryJson: string) => void): void;
  delete(): void;
}

export interface Controller {
  /**
   * Return the decisions left for the caller as a JSON array string, each carrying its kind and its
   * token's instance and node: [{"type":"entry|choice|messageDelivery","instanceId":s,"nodeId":s}].
   * For a choice, query the allowed values with getChoiceCandidates; for a message delivery, match the
   * messages seen against the criterion the request record carried.
   */
  getPendingDecisions(): string;
  /**
   * Return the next choice the decision task at the given token waits for, given the values selected so
   * far as a JSON array string, as a JSON object string. A decision task states its choices in order and a
   * later one may depend on the earlier ones, since the engine writes each chosen value into the status
   * before it evaluates the next condition, so the candidates are asked for one choice at a time.
   *
   * `{}` says the request no longer stands and the decision is to be dropped; `{"complete":true}` says
   * every choice has a value and the decision may be submitted; otherwise the answer is the next choice,
   * as {"attribute":s,"enumeration":[...]} for a drop-down or
   * {"attribute":s,"lowerBound":n,"upperBound":n,"lowest":n,"highest":n,"multipleOf":n?} for a number
   * input.
   *
   * A bounded choice is reported twice over. lowerBound and upperBound are the bounds as the condition
   * states them, with strictness and the attribute's type already resolved; lowest and highest are the
   * least and the greatest value that may be selected, being the multiples of multipleOf within those
   * bounds. A control offers the second pair, so that stepping from its minimum lands on values the
   * engine admits, and may tell its reader of the first where the two differ. Where the model states no
   * discretizer the step is the one the attribute's type implies, one for an integer or a boolean and
   * none for a decimal; where there is no step, lowest and highest are the bounds and multipleOf is
   * absent.
   */
  getChoiceCandidates(instanceId: string, nodeId: string, selectedValues: string): string;
  /**
   * Queue the entry of a waiting token, identified by its instance and node, for the next round. The
   * decision is {"instanceId":s,"nodeId":s,"status":{name:value}?}, the status in the shape a token record
   * renders it, scalars and objects alike; an attribute it does not name keeps its value. Returns
   * {"queued":true} or {"rejected":reason}, a status naming no status attribute of the token or giving a
   * value its attribute cannot take being rejected. The engine auto-resolves feasible non-sequential
   * entries itself.
   */
  enqueueEntryDecision(decisionJson: string): string;
  /**
   * Queue a choice for a waiting token for the next round. The decision is
   * {"instanceId":s,"nodeId":s,"choices":[...]}, one value per choice of the decision task. Returns
   * {"queued":true} or {"rejected":reason}.
   */
  enqueueChoiceDecision(decisionJson: string): string;
  /**
   * Queue the delivery of a message to a waiting token for the next round. The decision is
   * {"instanceId":s,"nodeId":s,"origin":s,"sender":s}, naming the chosen message by its origin and its
   * sender from the header. Returns {"queued":true} or {"rejected":reason}. The engine auto-resolves
   * directly addressed message deliveries itself.
   */
  enqueueMessageDeliveryDecision(decisionJson: string): string;
  /** Queue a clock tick that advances simulated time by one unit in the next round. */
  enqueueClockTickEvent(): string;
  /** Queue a termination event that ends execution in the next round. */
  enqueueTerminationEvent(): string;
  /**
   * Let the dispatcher at this position of the composition speak again. The position is the one it was
   * given in, so the caller that composed the controller knows it.
   */
  activate(index: number): void;
  /**
   * Silence the dispatcher at this position, so that the walk carries past it and what it would have
   * settled is left to whatever follows it, and to the caller where nothing does. One composition thereby
   * serves several ways of running a model, turned over between fetches without rebuilding anything. Only
   * dispatching is withheld: a silenced dispatcher goes on observing and is correct the moment it speaks
   * again. The queue cannot be silenced.
   */
  deactivate(index: number): void;
  /** Report whether the dispatcher at this position dispatches. */
  isActive(index: number): boolean;
  delete(): void;
}

export interface BPMNOSModule {
  /**
   * Report what the engine resolves as it builds a model, for a caller that must know it without running:
   * {"model":s,"inputs":{source:content}?} in, {"sequentialPerformers":[{"performer":s,"activities":[s]}],
   * "decisions":[{"node":s,"choices":[{"attribute":{"id":s,"name":s,"type":s},"kind":s,"discretized":b}]}]}
   * or {"error":message} out. The contents of the inputs are required because a model cannot be built
   * without the content of every input it declares, and are read for nothing else.
   *
   * Each decision task is reported with the choices it states, in order, each of them either an
   * enumeration or a pair of bounds, which kind names as "enumeration" or "bounds"; discretized says
   * whether a bounded one has a step, stated by the model or, for an integer or a boolean, implied by the
   * type of its attribute. Which of the two a choice is was settled when the model
   * was built, so a caller drawing a control takes it from here rather than reading the condition again.
   * Nothing here is evaluated, and what a choice may take is asked of the controller.
   */
  describeModel(descriptionJson: string): string;
  /** Parse a BPMN model XML into an input the engine is built from. */
  Input: { new (bpmnXml: string): Input };
  /**
   * Build an engine from an input, the data provider to draw scenarios from (for example
   * {"provider":"static"} or {"provider":"stochastic","seed":1,"clockTickDuration":"hold"}), the controller
   * driving every run, and a monitor observing it or null for an unobserved run. "clockTickDuration" is the
   * wall-clock time between two clock ticks of the data provider in milliseconds, zero by default, or
   * "hold", the data provider then never advancing time itself. The model of the input is built here, so
   * one input builds one engine. A run without a controller would fetch no event, so one is required.
   */
  Engine: { new (input: Input, providerJson: string, controller: Controller, monitor: Monitor | null): Engine };
  Monitor: { new (): Monitor };
  /**
   * Compose a controller of the dispatchers it compares, as {"evaluator":name?,"dispatchers":[name,...]}.
   *
   * On every fetch an event that is not a decision is dispatched as soon as the walk reaches it, and among
   * the decisions the one of the highest reward is dispatched, a tie going to the dispatcher listed first,
   * as the engine's greedy controller compares its own. A dispatcher is named by its class, or, for the
   * ones a greedy dispatcher drives, by the candidates class that distinguishes it: "Choices",
   * "SequentialEntries", "MessageDeliveries", and "EnqueuedEvents". The engine itself enters every
   * activity that is not a child of a sequential ad hoc subprocess and delivers every directly addressed
   * message, so that no dispatcher is composed for them. The evaluator
   * is "GuidedEvaluator" (the default) or "LocalEvaluator", and every evaluating dispatcher shares it.
   *
   * What a dispatcher settles is settled without the caller; what none of them settles waits for what the
   * caller enqueues, which the one "EnqueuedEvents" dispatches as events rather than decisions, so its
   * position in the list is the precedence of the caller's decisions. Exactly one is required: without it nothing could be enqueued,
   * and with several the precedence would be undefined. No dispatcher advances time: the data provider
   * does, or the engine when it is let advance time.
   */
  Controller: { new (compositionJson: string): Controller };
}

/** Instantiate the WebAssembly module. The wasm is resolved relative to this module. */
export default function createBPMNOS(): Promise<BPMNOSModule>;
