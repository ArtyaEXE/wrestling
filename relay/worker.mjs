const route = /^\/v1\/(host|join)\/([1-9]\d{8})\/([a-f0-9]{16})$/;
const reply = (status, body) => new Response(body, {status});
function cloudflareUpgrade() {
  const pair = new WebSocketPair();
  return {server: pair[1], response: new Response(null, {status: 101, webSocket: pair[0]})};
}

export default {
  fetch(request, env) {
    const match = route.exec(new URL(request.url).pathname);
    if (!match || request.method !== "GET") return reply(404, "Unknown room route");
    if (request.headers.get("Upgrade")?.toLowerCase() !== "websocket")
      return reply(426, "WebSocket required");
    return env.ROOMS.get(env.ROOMS.idFromName(match[2])).fetch(request);
  }
};

export class CoopRoom {
  constructor(ctx) { this.ctx = ctx; }

  fetch(request) {
    return this.open(request, cloudflareUpgrade);
  }

  open(request, upgrade) {
    const [, role, , build] = route.exec(new URL(request.url).pathname);
    const sockets = this.ctx.getWebSockets();
    const host = this.ctx.getWebSockets("host")[0];
    if (role === "host" && sockets.length) return reply(409, "Room in use");
    if (role === "join") {
      if (!host || host.readyState !== 1) return reply(404, "Room closed");
      const info = host.deserializeAttachment();
      if (info.paired || sockets.length !== 1) return reply(409, "Room full");
      if (info.build !== build) return reply(412, "Build mismatch");
    }
    const {server, response} = upgrade(request);
    this.ctx.acceptWebSocket(server, [role]);
    if (role === "host") {
      server.serializeAttachment({build, paired: false, session: crypto.randomUUID()});
      server.send("WAIT");
    } else {
      const info = host.deserializeAttachment();
      host.serializeAttachment({...info, paired: true});
      server.serializeAttachment({session: info.session});
      server.send("READY");
      host.send("READY");
    }
    return response;
  }

  webSocketMessage(socket, data) {
    const {session} = socket.deserializeAttachment();
    const peer = this.ctx.getWebSockets().find(s => s !== socket && s.deserializeAttachment()?.session === session);
    // Native packets are 13 bytes. Start and the first input may be sent together.
    if (!peer || !(data instanceof ArrayBuffer) || !data.byteLength ||
        data.byteLength > 104 || data.byteLength % 13) {
      socket.close(1008, "Invalid match data");
      return;
    }
    try { peer.send(data); }
    catch { socket.close(1001, "Partner left"); }
  }

  webSocketClose(socket) { this.disconnect(socket); }
  webSocketError(socket) { this.disconnect(socket); }

  disconnect(socket) {
    // An old close callback can arrive after its room has already been reused.
    const peerTag = socket.deserializeAttachment()?.session;
    for (const client of this.ctx.getWebSockets()) {
      if (client !== socket && (!peerTag || client.deserializeAttachment()?.session !== peerTag)) continue;
      try { client.close(1000, client === socket ? "Closed" : "Partner left"); }
      catch { /* Already closed. */ }
    }
  }
}
