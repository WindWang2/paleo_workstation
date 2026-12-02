// Fixed reviewed A2/M3 orchestration. All model transport/tool effects stay in C++.
const SHA256_K = new Uint32Array([
  0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
  0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
  0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
  0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
  0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
  0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
  0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
  0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2,
]);
const SHA256_INIT = [
  0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
  0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19,
];
const SNAPSHOT_PREFIX = Buffer.from("paleo.pi-tool-snapshot.v1\0", "ascii");

function sha256Hex(bytes) {
  const len = bytes.length;
  const rem = (len + 9) % 64;
  const padZero = rem === 0 ? 0 : 64 - rem;
  const padded = new Uint8Array(len + 1 + padZero + 8);
  padded.set(bytes, 0);
  padded[len] = 0x80;
  const bitLen = len * 8;
  const high = Math.floor(bitLen / 0x100000000);
  const low = bitLen >>> 0;
  const tail = padded.length - 8;
  padded[tail] = (high >>> 24) & 0xff;
  padded[tail + 1] = (high >>> 16) & 0xff;
  padded[tail + 2] = (high >>> 8) & 0xff;
  padded[tail + 3] = high & 0xff;
  padded[tail + 4] = (low >>> 24) & 0xff;
  padded[tail + 5] = (low >>> 16) & 0xff;
  padded[tail + 6] = (low >>> 8) & 0xff;
  padded[tail + 7] = low & 0xff;
  const h = SHA256_INIT.slice();
  const w = new Uint32Array(64);
  for (let offset = 0; offset < padded.length; offset += 64) {
    for (let i = 0; i < 16; i += 1) {
      const j = offset + i * 4;
      w[i] = ((padded[j] << 24) | (padded[j + 1] << 16) | (padded[j + 2] << 8) | padded[j + 3]) >>> 0;
    }
    for (let i = 16; i < 64; i += 1) {
      const x0 = w[i - 15], x1 = w[i - 2];
      const s0 = ((x0 >>> 7) | (x0 << 25)) ^ ((x0 >>> 18) | (x0 << 14)) ^ (x0 >>> 3);
      const s1 = ((x1 >>> 17) | (x1 << 15)) ^ ((x1 >>> 19) | (x1 << 13)) ^ (x1 >>> 10);
      w[i] = (w[i - 16] + s0 + w[i - 7] + s1) >>> 0;
    }
    let [a, b, c, d, e, f, g, hh] = h;
    for (let i = 0; i < 64; i += 1) {
      const s1 = ((e >>> 6) | (e << 26)) ^ ((e >>> 11) | (e << 21)) ^ ((e >>> 25) | (e << 7));
      const ch = (e & f) ^ ((~e) & g);
      const t1 = (hh + s1 + ch + SHA256_K[i] + w[i]) >>> 0;
      const s0 = ((a >>> 2) | (a << 30)) ^ ((a >>> 13) | (a << 19)) ^ ((a >>> 22) | (a << 10));
      const maj = (a & b) ^ (a & c) ^ (b & c);
      const t2 = (s0 + maj) >>> 0;
      hh = g; g = f; f = e; e = (d + t1) >>> 0;
      d = c; c = b; b = a; a = (t1 + t2) >>> 0;
    }
    h[0] = (h[0] + a) >>> 0; h[1] = (h[1] + b) >>> 0;
    h[2] = (h[2] + c) >>> 0; h[3] = (h[3] + d) >>> 0;
    h[4] = (h[4] + e) >>> 0; h[5] = (h[5] + f) >>> 0;
    h[6] = (h[6] + g) >>> 0; h[7] = (h[7] + hh) >>> 0;
  }
  return h.map(v => (v >>> 0).toString(16).padStart(8, "0")).join("");
}

function u32LE(value) {
  const buf = Buffer.allocUnsafe(4);
  buf.writeUInt32LE(value >>> 0, 0);
  return buf;
}

function u64LE(bigValue) {
  const buf = Buffer.allocUnsafe(8);
  buf.writeBigUInt64LE(BigInt(bigValue), 0);
  return buf;
}

function computeSnapshotDigest(revisionStr, entries) {
  const parts = [SNAPSHOT_PREFIX, u64LE(BigInt(revisionStr)), u32LE(entries.length)];
  for (const entry of entries) {
    parts.push(u32LE(entry.nameBuf.length), entry.nameBuf);
    parts.push(u32LE(entry.descBuf.length), entry.descBuf);
    parts.push(u32LE(entry.paramsBuf.length), entry.paramsBuf);
  }
  return sha256Hex(Buffer.concat(parts));
}

export function createConversation({ protocol = "paleo.pi-conversation.v1", Agent, AssistantMessageEventStream, send, fatal, versions }) {
  const isV2 = protocol === "paleo.pi-conversation.v2";
  if (protocol !== "paleo.pi-conversation.v1" && !isV2) fatal("pi_conversation_identity");
  let identity, hostSequence = 0n, peerSequence = 0n, phase = "opening";
  let agent, model, round = 0, definitionsBytes = 0, retainedHistoryBytes = 0, abortReason = "", totalTextBytes = 0, modelFailed = false;
  let activeRevision = "", activeDigest = "", pendingSnapshot = null, boundaryResolve = null, snapshotFailed = "";
  let tools = new Map();
  const calls = new Map(), results = new Map(), pending = new Map();
  const zeroUsage = () => ({ input: 0, output: 0, cacheRead: 0, cacheWrite: 0, totalTokens: 0,
    cost: { input: 0, output: 0, cacheRead: 0, cacheWrite: 0, total: 0 } });
  const keys = (value, names) => value && typeof value === "object" && !Array.isArray(value) &&
    Object.keys(value).sort().join(",") === names.split(",").sort().join(",");
  const matches = (pattern, value) => typeof value === "string" && pattern.exec(value)?.[0] === value;
  const safeId = value => matches(/^[a-zA-Z0-9_-]{1,128}$/, value);
  const shaHex = value => matches(/^[0-9a-f]{64}$/, value);
  const counter = value => matches(/^(0|[1-9][0-9]{0,19})$/, value) && BigInt(value) <= 18446744073709551615n;
  const emit = (type, payload = {}) => send({ ...identity, protocol, type, payload, sequence: String(++peerSequence) });
  const partial = value => ({ ...value, content: value.content.map(item => ({ ...item })) });
  function makeToolEntry(name, description, parameters) {
    return {
      name, label: name, description, parameters,
      execute: async callId => { if (!results.has(callId)) fatal("pi_tool_state"); return results.get(callId); }
    };
  }
  function resolveBoundary(update = undefined) {
    if (!boundaryResolve) return;
    const resolve = boundaryResolve;
    boundaryResolve = null;
    resolve(update);
  }
  function rejectSnapshot(revision, code) {
    pendingSnapshot = null;
    if (!snapshotFailed) snapshotFailed = code;
    void emit("snapshot_reject", { revision: String(revision ?? ""), code }).catch(() => fatal("pi_process_write_failed"));
    resolveBoundary(undefined);
  }
  function failModel(code) {
    if (!model) return;
    const current = model; model = undefined;
    if (!abortReason) modelFailed = true;
    const reason = abortReason ? "aborted" : "error";
    current.message.stopReason = reason; current.message.errorMessage = code;
    current.stream.push({ type: "error", reason, error: partial(current.message) }); current.stream.end();
  }
  function toolError(code) { return { content: [{ type: "text", text: JSON.stringify({ code }) }], isError: true }; }
  function settle(code) {
    failModel(code);
    for (const entry of pending.values()) entry.resolve(toolError(code)); pending.clear();
  }
  function streamFn(_model, _context, options) {
    const stream = new AssistantMessageEventStream();
    const stopCode = abortReason || snapshotFailed || (options?.signal?.aborted ? "interrupted" : "");
    if (stopCode) {
      const reason = abortReason ? "aborted" : "error";
      const aborted = { role: "assistant", content: [{ type: "text", text: "" }], api: "paleo-host", provider: "paleo-host",
        model: "host-owned", usage: zeroUsage(), stopReason: reason, errorMessage: stopCode, timestamp: Date.now() };
      stream.push({ type: "start", partial: partial(aborted) });
      stream.push({ type: "error", reason, error: partial(aborted) });
      stream.end();
      return stream;
    }
    const message = { role: "assistant", content: [{ type: "text", text: "" }], api: "paleo-host", provider: "paleo-host",
      model: "host-owned", usage: zeroUsage(), stopReason: "pending", timestamp: Date.now() };
    if (model || phase !== "running" || ++round > 6) { fatal("pi_model_state"); return stream; }
    model = { stream, message, round: String(round), bytes: 0, ids: new Set() };
    stream.push({ type: "start", partial: partial(message) });
    if (options?.signal) options.signal.addEventListener("abort", () => failModel(abortReason || "interrupted"), { once: true });
    const reqPayload = isV2
      ? { round: String(round), revision: activeRevision, digest: activeDigest }
      : { round: String(round) };
    void emit("model_request", reqPayload).catch(() => fatal("pi_process_write_failed"));
    return stream;
  }
  async function prepareNextTurnWithContext(turnContext) {
    if (!isV2 || abortReason || snapshotFailed || phase !== "running" || round >= 6) return undefined;
    const nextTools = await new Promise(resolve => {
      boundaryResolve = resolve;
      void emit("turn_boundary", { round: String(round + 1), activeRevision, activeDigest }).catch(() => {
        boundaryResolve = null;
        if (!snapshotFailed) snapshotFailed = "pi_process_write_failed";
        resolve(undefined);
      });
    });
    if (!Array.isArray(nextTools) || abortReason || snapshotFailed) return undefined;
    if (typeof agent?.setTools === "function") agent.setTools(nextTools);
    return { context: { ...(turnContext?.context ?? {}), tools: nextTools } };
  }
  async function run() {
    const config = { streamFn, toolExecution: "sequential", initialState: { tools: [...tools.values()] } };
    if (isV2) config.prepareNextTurnWithContext = prepareNextTurnWithContext;
    agent = new Agent(config);
    // This awaited event also covers core schema/unknown-tool rejections. C++
    // validates/returns every admitted call, so model history never lacks a result.
    agent.subscribe(async (event, signal) => {
      if (event.type !== "tool_execution_start" || signal.aborted) return;
      const call = calls.get(event.toolCallId);
      if (!call || pending.has(call.id) || results.has(call.id)) fatal("pi_tool_state");
      const result = new Promise(resolve => pending.set(call.id, { resolve, round: call.round }));
      await emit("tool_request", { round: call.round, callId: call.id });
      results.set(call.id, await result);
    });
    try {
      await agent.prompt("Host-owned conversation turn; model context and authorization remain in C++.");
      await agent.waitForIdle();
      if (pending.size || model) fatal("pi_idle_state");
      phase = "idle";
      const code = abortReason || (modelFailed || snapshotFailed ? "error" : "ok");
      await emit("idle", { code });
    } catch { fatal("pi_agent_failed"); }
  }
  function abort(reason) {
    if (reason !== "cancelled" && reason !== "interrupted") fatal("pi_abort_invalid");
    abortReason = reason; pendingSnapshot = null; resolveBoundary(undefined); agent?.abort(); settle(reason);
    if (!agent) { phase = "idle"; void emit("idle", { code: reason }).catch(() => fatal("pi_process_write_failed")); }
  }
  function modelFrame(type, payload) {
    if (!model || payload.round !== model.round || abortReason) fatal("pi_model_state");
    const current = model;
    if (type === "model_delta") {
      if (!keys(payload, "round,text") || typeof payload.text !== "string") fatal("pi_model_invalid");
      const bytes = Buffer.byteLength(payload.text);
      current.bytes += bytes; totalTextBytes += bytes;
      if (bytes > 16 * 1024 || current.bytes > 4 * 1024 * 1024 || totalTextBytes > 24 * 1024 * 1024) fatal("pi_model_budget");
      current.message.content[0].text += payload.text;
      current.stream.push({ type: "text_delta", contentIndex: 0, delta: payload.text, partial: partial(current.message) });
    } else if (type === "model_call") {
      if (!keys(payload, "round,callId,name,argumentsJson") || !safeId(payload.callId) || typeof payload.name !== "string" ||
          payload.name.length > 128 || typeof payload.argumentsJson !== "string" || Buffer.byteLength(payload.argumentsJson) > 16 * 1024 ||
          current.ids.has(payload.callId) || calls.has(payload.callId) || current.ids.size >= 8 || calls.size >= 16) fatal("pi_tool_invalid");
      let argumentsValue;
      try { argumentsValue = JSON.parse(payload.argumentsJson); } catch { fatal("pi_tool_invalid"); }
      if (!argumentsValue || typeof argumentsValue !== "object" || Array.isArray(argumentsValue)) fatal("pi_tool_invalid");
      current.ids.add(payload.callId); calls.set(payload.callId, { id: payload.callId, round: current.round });
      const call = { type: "toolCall", id: payload.callId, name: payload.name, arguments: argumentsValue };
      current.message.content.push(call);
      current.stream.push({ type: "toolcall_end", contentIndex: current.message.content.length - 1, toolCall: call, partial: partial(current.message) });
    } else if (type === "model_end") {
      if (!keys(payload, "round,reason") || typeof payload.reason !== "string") fatal("pi_model_invalid");
      current.message.stopReason = current.ids.size ? "toolUse" : payload.reason === "length" ? "length" : "stop";
      model = undefined; current.stream.push({ type: "done", reason: current.message.stopReason, message: partial(current.message) }); current.stream.end();
    } else {
      if (!keys(payload, "round,code") || !safeId(payload.code)) fatal("pi_model_invalid");
      failModel(payload.code);
    }
  }
  function handleSnapshotBegin(value) {
    const canStage = isV2 && ((phase === "configuring" && !activeRevision) || (phase === "running" && boundaryResolve !== null));
    if (!canStage || pendingSnapshot || !keys(value, "revision,count,digest") || !counter(value.revision) ||
        !Number.isInteger(value.count) || value.count < 0 || value.count > 128 || !shaHex(value.digest)) {
      fatal("pi_snapshot_state");
    }
    const expectedRev = activeRevision ? BigInt(activeRevision) + 1n : 1n;
    if (BigInt(value.revision) !== expectedRev) { rejectSnapshot(value.revision, "pi_snapshot_revision_mismatch"); return; }
    pendingSnapshot = { revision: value.revision, count: value.count, digest: value.digest, entries: [], names: new Set(), nextTools: new Map(), wireBytes: 0 };
    void emit("snapshot_ready", { revision: value.revision }).catch(() => fatal("pi_process_write_failed"));
  }
  function handleToolDefinitionV2(value) {
    if (!pendingSnapshot || !keys(value, "revision,index,name,description,parametersJson") || value.revision !== pendingSnapshot.revision ||
        !Number.isInteger(value.index) || value.index !== pendingSnapshot.entries.length || value.index >= pendingSnapshot.count ||
        !matches(/^paleo\.[a-zA-Z0-9_]+$/, value.name) || pendingSnapshot.names.has(value.name) ||
        typeof value.description !== "string" || typeof value.parametersJson !== "string") {
      rejectSnapshot(value?.revision, "pi_tool_definition_invalid"); return;
    }
    const nameBuf = Buffer.from(value.name, "utf8");
    const descBuf = Buffer.from(value.description, "utf8");
    const paramsBuf = Buffer.from(value.parametersJson, "utf8");
    if (paramsBuf.length > 16 * 1024) { rejectSnapshot(pendingSnapshot.revision, "pi_tool_schema_too_large"); return; }
    const wire = nameBuf.length + descBuf.length + paramsBuf.length;
    pendingSnapshot.wireBytes += wire;
    if (definitionsBytes + pendingSnapshot.wireBytes > 512 * 1024) { rejectSnapshot(pendingSnapshot.revision, "pi_configuration_budget"); return; }
    let parameters;
    try { parameters = JSON.parse(value.parametersJson); } catch { parameters = null; }
    if (!parameters || typeof parameters !== "object" || Array.isArray(parameters)) {
      rejectSnapshot(pendingSnapshot.revision, "pi_tool_definition_invalid"); return;
    }
    pendingSnapshot.names.add(value.name);
    pendingSnapshot.entries.push({ name: value.name, nameBuf, descBuf, paramsBuf, wireBytes: wire });
    pendingSnapshot.nextTools.set(value.name, makeToolEntry(value.name, value.description, parameters));
    void emit("configured", { revision: value.revision, index: value.index, name: value.name }).catch(() => fatal("pi_process_write_failed"));
  }
  function handleSnapshotCommit(value) {
    if (!pendingSnapshot || !keys(value, "revision,count,digest") || value.revision !== pendingSnapshot.revision ||
        value.count !== pendingSnapshot.count || pendingSnapshot.entries.length !== pendingSnapshot.count ||
        value.digest !== pendingSnapshot.digest) {
      rejectSnapshot(value?.revision, "pi_snapshot_commit_invalid"); return;
    }
    if (computeSnapshotDigest(pendingSnapshot.revision, pendingSnapshot.entries) !== pendingSnapshot.digest) {
      rejectSnapshot(pendingSnapshot.revision, "pi_snapshot_digest_mismatch"); return;
    }
    let deltaHistory = 0;
    if (boundaryResolve !== null) {
      deltaHistory = 256;
      for (const entry of pendingSnapshot.entries) {
        if (!tools.has(entry.name)) deltaHistory += entry.wireBytes + 32;
      }
      for (const oldName of tools.keys()) {
        if (!pendingSnapshot.names.has(oldName)) deltaHistory += Buffer.byteLength(oldName, "utf8") + 32;
      }
      if (retainedHistoryBytes + deltaHistory > 512 * 1024) {
        rejectSnapshot(pendingSnapshot.revision, "pi_history_budget_exceeded"); return;
      }
    }
    definitionsBytes += pendingSnapshot.wireBytes;
    retainedHistoryBytes += deltaHistory;
    tools = pendingSnapshot.nextTools;
    activeRevision = pendingSnapshot.revision;
    activeDigest = pendingSnapshot.digest;
    pendingSnapshot = null;
    void emit("snapshot_ack", { revision: activeRevision, digest: activeDigest }).catch(() => fatal("pi_process_write_failed"));
    if (boundaryResolve !== null) resolveBoundary([...tools.values()]);
  }
  function accept(frame) {
    if (!keys(frame, "protocol,type,sessionId,generation,turnId,nonce,sequence,payload") || frame.protocol !== protocol ||
        !counter(frame.sequence) || BigInt(frame.sequence) !== ++hostSequence || !keys(frame.payload, Object.keys(frame.payload ?? {}).join(","))) fatal("pi_conversation_identity");
    if (!identity) {
      if (process.versions.node !== versions.nodeVersion) fatal("pi_node_version");
      const validOpen = isV2
        ? (keys(frame.payload, "toolSelection") && frame.payload.toolSelection === "snapshot-v1")
        : keys(frame.payload, "");
      if (frame.type !== "open" || !validOpen || !safeId(frame.sessionId) || !safeId(frame.turnId) ||
          !counter(frame.generation) || !matches(/^[0-9a-f]{32}$/, frame.nonce)) fatal("pi_conversation_identity");
      identity = { sessionId: frame.sessionId, generation: frame.generation, turnId: frame.turnId, nonce: frame.nonce };
      phase = "configuring";
      const openedPayload = { ...versions, toolExecution: "sequential", modelTransport: "host-only", sandboxed: false };
      if (isV2) openedPayload.toolSelection = "snapshot-v1";
      void emit("opened", openedPayload).catch(() => fatal("pi_process_write_failed"));
      return;
    }
    for (const key of ["sessionId", "generation", "turnId", "nonce"]) if (frame[key] !== identity[key]) fatal("pi_conversation_identity");
    if (frame.type === "abort") {
      if (!keys(frame.payload, "reason") || phase === "closed") fatal("pi_abort_invalid"); abort(frame.payload.reason); return;
    }
    if (frame.type === "close") {
      if (!keys(frame.payload, "") || phase !== "idle") fatal("pi_close_state"); phase = "closed";
      void emit("closed").then(() => process.exit(0), () => fatal("pi_process_write_failed")); return;
    }
    if (isV2 && frame.type === "snapshot_begin") { handleSnapshotBegin(frame.payload); return; }
    if (isV2 && frame.type === "tool_definition") { handleToolDefinitionV2(frame.payload); return; }
    if (isV2 && frame.type === "snapshot_commit") { handleSnapshotCommit(frame.payload); return; }
    if (isV2 && frame.type === "snapshot_reuse") {
      if (phase !== "running" || !boundaryResolve || pendingSnapshot || !keys(frame.payload, "revision,digest") ||
          frame.payload.revision !== activeRevision || frame.payload.digest !== activeDigest) fatal("pi_snapshot_mismatch");
      resolveBoundary(undefined); return;
    }
    if (frame.type === "tool_definition") {
      const value = frame.payload;
      if (phase !== "configuring" || !keys(value, "name,description,parametersJson") || typeof value.name !== "string" ||
          !matches(/^paleo\.[a-zA-Z0-9_]+$/, value.name) || typeof value.description !== "string" ||
          typeof value.parametersJson !== "string" || tools.has(value.name) || tools.size >= 128) fatal("pi_tool_definition_invalid");
      definitionsBytes += Buffer.byteLength(JSON.stringify(value)); if (definitionsBytes > 512 * 1024) fatal("pi_configuration_budget");
      let parameters; try { parameters = JSON.parse(value.parametersJson); } catch { fatal("pi_tool_definition_invalid"); }
      if (!parameters || typeof parameters !== "object" || Array.isArray(parameters)) fatal("pi_tool_definition_invalid");
      tools.set(value.name, makeToolEntry(value.name, value.description, parameters));
      void emit("configured", { name: value.name }).catch(() => fatal("pi_process_write_failed")); return;
    }
    if (frame.type === "start") {
      if (phase !== "configuring") fatal("pi_start_state");
      if (isV2) {
        if (pendingSnapshot || !keys(frame.payload, "revision,digest") || activeRevision !== "1" ||
            frame.payload.revision !== activeRevision || frame.payload.digest !== activeDigest) fatal("pi_start_state");
      } else if (!keys(frame.payload, "")) {
        fatal("pi_start_state");
      }
      phase = "running"; void run(); return;
    }
    if (frame.type === "tool_result") {
      const value = frame.payload, entry = pending.get(value.callId);
      if (!keys(value, "round,callId,ok,content") || !entry || value.round !== entry.round || typeof value.ok !== "boolean" ||
          typeof value.content !== "string" || Buffer.byteLength(value.content) > 32 * 1024) fatal("pi_tool_result_invalid");
      pending.delete(value.callId); entry.resolve({ content: [{ type: "text", text: value.content }], isError: !value.ok }); return;
    }
    if (!["model_delta", "model_call", "model_end", "model_error"].includes(frame.type)) fatal("pi_conversation_type");
    modelFrame(frame.type, frame.payload);
  }
  return { accept, end: () => { resolveBoundary(undefined); agent?.abort(); settle("interrupted"); } };
}
