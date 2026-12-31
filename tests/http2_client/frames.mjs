import assert from 'node:assert/strict';
import { once } from 'node:events';
import { createServer } from 'node:net';

const DATA = 0, HEADERS = 1, RESET = 3, SETTINGS = 4, PING = 6, UPDATE = 8;
const preface = Buffer.from('PRI * HTTP/2.0\r\n\r\nSM\r\n\r\n');

function number(value) {
    const bytes = Buffer.alloc(4);
    bytes.writeUInt32BE(value);
    return bytes;
}

async function* frames(socket) {
    let buffer = Buffer.alloc(0);
    let started = false;
    for await (const chunk of socket) {
        buffer = Buffer.concat([buffer, chunk]);
        if (!started) {
            if (buffer.length < preface.length) continue;
            assert.deepEqual(buffer.subarray(0, preface.length), preface);
            buffer = buffer.subarray(preface.length);
            started = true;
        }
        while (buffer.length >= 9) {
            const size = buffer.readUIntBE(0, 3);
            assert(size <= 16384);
            if (buffer.length < 9 + size) break;
            yield { type: buffer[3], flags: buffer[4], id: buffer.readUInt32BE(5),
                    body: buffer.subarray(9, 9 + size) };
            buffer = buffer.subarray(9 + size);
        }
    }
}

async function exercise(socket) {
    const input = frames(socket);
    const trace = [];
    let credit = 65535;
    function send(type, flags, id, body = Buffer.alloc(0)) {
        const header = Buffer.alloc(9);
        header.writeUIntBE(body.length, 0, 3);
        header[3] = type;
        header[4] = flags;
        header.writeUInt32BE(id, 5);
        socket.write(Buffer.concat([header, body]));
        if (type === DATA) {
            credit -= body.length;
            assert(credit >= 0);
        }
    }
    const window = n => send(SETTINGS, 0, 0, Buffer.concat([Buffer.from([0, 4]), number(n)]));
    const update = (id, n) => send(UPDATE, 0, id, number(n));
    const ping = token => send(PING, 0, 0, Buffer.from(token));
    function reply(id, value) {
        send(HEADERS, 4, id, Buffer.from([0x88])); // HPACK :status 200
        send(DATA, 1, id, Buffer.from(value));
    }
    async function read(...types) {
        for (;;) {
            const { value: f } = await input.next();
            assert(f, 'unexpected EOF');
            trace.push([f.type, f.id, f.type === UPDATE ? f.body.readUInt32BE() : f.body.length]);
            if (f.type === UPDATE && !f.id) {
                credit += f.body.readUInt32BE();
                continue;
            }
            assert(types.includes(f.type), 'unexpected frame ' + JSON.stringify(trace.at(-1)));
            return f;
        }
    }
    async function ack(token) {
        const f = await read(PING);
        assert.equal(f.flags, 1);
        assert.equal(f.body.toString(), token);
    }

    window(0);
    assert.equal((await read(SETTINGS)).flags, 0);
    send(SETTINGS, 1, 0);
    assert.equal((await read(SETTINGS)).flags, 1);
    const streams = [(await read(HEADERS)).id, (await read(HEADERS)).id];
    assert.deepEqual(streams, [1, 3]);

    // Both uploads become writable together. Neither can drain before the other starts.
    window(24576);
    assert.equal((await read(SETTINGS)).flags, 1);
    const ids = new Map(), totals = new Map([[1, 0], [3, 0]]);
    async function upload(limit, expectedId) {
        const { id, body, flags } = await read(DATA);
        if (expectedId) assert.equal(id, expectedId);
        const tag = String.fromCharCode(body[0]);
        assert(tag === 'L' || tag === 'S');
        assert(body.equals(Buffer.alloc(body.length, tag)));
        if (!ids.has(tag)) ids.set(tag, id);
        assert.equal(ids.get(tag), id);
        const total = totals.get(id) + body.length;
        totals.set(id, total);
        assert(total <= limit);
        assert.equal(flags & 1, Number(total === (tag === 'S' ? 32768 : 131072)));
        return id;
    }
    const first = await upload(24576);
    assert.notEqual(await upload(24576), first);
    while (totals.get(1) + totals.get(3) < 49152) await upload(24576);
    const big = ids.get('L'), small = ids.get('S');
    assert(big && small);

    // Both windows become -24576. Only the small stream gets positive credit.
    window(0);
    assert.equal((await read(SETTINGS)).flags, 1);
    update(big, 24576);
    update(small, 32768);
    while (totals.get(small) < 32768) await upload(32768, small);
    reply(small, 'small');
    ping('stream00');
    await ack('stream00');

    // With ample stream credit the next stop must be the connection boundary.
    update(big, 131072 - 24576);
    while (totals.get(big) < 32767) await upload(32767, big);
    ping('conn0000');
    await ack('conn0000');
    update(0, 131072 - 32767);
    while (totals.get(big) < 131072) await upload(131072, big);
    reply(big, 'large');

    // Suspend consumption of the first event until a nested GET completes.
    // A PING round trip fences all 65535 bytes without using a sleep.
    const events = (await read(HEADERS)).id;
    send(HEADERS, 4, events, Buffer.concat([Buffer.from([0x88, 0x0f, 16, 17]), Buffer.from('text/event-stream')]));
    for (let i = 0; i < 4; ++i)
        send(DATA, 0, events, Buffer.from('data: ' + 'x'.repeat(i === 3 ? 16375 : 16376) + '\n\n'));
    const other = (await read(HEADERS)).id;
    ping('consumer');
    await ack('consumer');
    reply(other, 'release');
    const consumed = await read(UPDATE);
    assert.equal(consumed.id, events);
    assert(consumed.body.readUInt32BE() > 0 && consumed.body.readUInt32BE() <= 65535);
    send(DATA, 1, events);

    // Replenish the connection but keep the upload's stream window at zero.
    update(0, 65535);
    let post = await read(HEADERS), gate = await read(HEADERS);
    if (post.flags & 1) [post, gate] = [gate, post];
    assert.equal(post.flags & 1, 0);
    assert.equal(gate.flags & 1, 1);
    reply(gate.id, 'cancel');
    const reset = await read(RESET);
    assert.equal(reset.id, post.id);
    assert.equal(reset.body.readUInt32BE(), 8);
    reply((await read(HEADERS)).id, 'done');
    return trace;
}

export async function testFrames(run) {
    const server = createServer();
    const sockets = [];
    const checked = new Promise((resolve, reject) => {
        server.on('connection', socket => {
            sockets.push(socket);
            exercise(socket).then(resolve, reject);
        });
    });
    server.listen(0, '127.0.0.1');
    await once(server, 'listening');
    try {
        const [trace] = await Promise.all([checked, run('http://127.0.0.1:' + server.address().port)]);
        assert.equal(sockets.length, 1);
        console.log(JSON.stringify({ mode: 'frames', tcp: sockets.length, trace }));
    } finally {
        for (const socket of sockets) socket.destroy();
        server.close();
    }
}
