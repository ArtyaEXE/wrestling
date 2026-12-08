// Offline test adapter for the Durable Object WebSocket API on Deno.
import worker, {CoopRoom} from "../worker.mjs";

const rooms = new Map();
const transitMs = Number(Deno.args[0] ?? 0);
const freezeMs = Number(Deno.args[1] ?? 0);
function room(id) {
  if (rooms.has(id)) return rooms.get(id);
  const clients = new Map();
  const ctx = {
    getWebSockets: tag => [...clients.keys()].filter(ws => !tag || clients.get(ws) === tag),
    acceptWebSocket(ws, [tag]) { clients.set(ws, tag); }
  };
  const instance = new CoopRoom(ctx);
  const stub = {fetch(req) {
    return instance.open(req, request => {
      const {response, socket} = Deno.upgradeWebSocket(request);
      const queued = [];
      let attachment;
      const server = {
        get readyState() { return socket.readyState; },
        serializeAttachment(value) { attachment = structuredClone(value); },
        deserializeAttachment() { return attachment; },
        send(data) { if (socket.readyState === 0) queued.push(data); else socket.send(data); },
        close(code, reason) { socket.close(code, reason); }
      };
      socket.binaryType = "arraybuffer";
      socket.onopen = () => { for (const data of queued) socket.send(data); };
      let held = null, injected = false;
      // Apply the same ordered transit delay to data and the close notification.
      // The real socket may close while its earlier frames are still in simulated transit.
      function transit(deliver, freeze = false) {
        if (held) { held.push(deliver); return; }
        if (freeze) {
          injected = true;
          held = [deliver];
          setTimeout(() => { for (const send of held) send(); held = null; }, transitMs + freezeMs);
        } else if (transitMs) setTimeout(deliver, transitMs);
        else deliver();
      }
      socket.onmessage = e => {
        const packet = new DataView(e.data);
        const freeze = freezeMs && !injected && packet.byteLength >= 13 &&
          packet.getUint8(0) === 4 && packet.getUint32(1) >= 400;
        transit(() => instance.webSocketMessage(server, e.data), freeze);
      };
      socket.onclose = () => transit(() => { clients.delete(server); instance.webSocketClose(server); });
      socket.onerror = () => instance.webSocketError(server);
      return {server, response};
    });
  }};
  rooms.set(id, stub);
  return stub;
}
Deno.serve({hostname: "127.0.0.1", port: 0, onListen({port}) { console.log("PORT", port); }},
  req => worker.fetch(req, {ROOMS: {idFromName: id => id, get: room}}));
