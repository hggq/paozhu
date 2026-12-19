// node tests/http2_client/run.mjs <driver> [concurrency] [steady_requests]
import assert from 'node:assert/strict';
import { execFile, execFileSync, spawn } from 'node:child_process';
import { promisify } from 'node:util';
import { testFrames } from './frames.mjs';
import { once } from 'node:events';
import { mkdirSync, mkdtempSync, readFileSync, rmSync, writeFileSync } from 'node:fs';
import { createSecureServer, createServer as createClearServer, constants } from 'node:http2';
import { createServer } from 'node:https';
import { join, resolve } from 'node:path';
import { createInterface } from 'node:readline';
import { fileURLToPath } from 'node:url';

const [, , driver, concurrency = '8', steady = '128'] = process.argv;
assert(driver && [concurrency, steady].every(n => Number.isSafeInteger(+n) && +n > 0),
       'usage: node run.mjs <driver> [concurrency=8] [steady_requests=128]');
const build = fileURLToPath(new URL('../../build/', import.meta.url));
mkdirSync(build, { recursive: true });
const dir = mkdtempSync(join(build, 'h2-live-'));
const cert = join(dir, 'server.pem');
const key = join(dir, 'key.pem');
const file = Buffer.alloc(512 * 1024, 0x7a);

async function run(mode, tls) {
    const benchmark = ['h1', 'isolated', 'shared'].includes(mode);
    const offers = [];
    const pinned = ['pinned', 'clear', 'dropped'].includes(mode);
    const settings = { maxConcurrentStreams: pinned || mode === 'cap' ? 2 : Math.max(100, +concurrency) };
    const server = mode === 'noalpn' ? createServer({ ...tls, ALPNProtocols: [] }) :
        mode === 'fallback' ? createServer({
        ...tls, ALPNCallback({ protocols }) {
            offers.push(protocols);
            return protocols.find(p => p === 'http/1.1');
        }
    }) : mode === 'clear' ? createClearServer({ settings }) : createSecureServer({ ...tls, allowHTTP1: true, settings });
    const sockets = new Set();
    const routes = new Map();
    const sessions = new WeakMap();
    const problems = [];
    const counters = () => ({ tcp: 0, handshakes: 0, http1: 0, streams: 0, max_active_per_session: 0 });
    let counts = counters();
    let sessionId = 0;
    server.on('connection', socket => {
        counts.tcp++;
        sockets.add(socket);
        socket.once('close', () => sockets.delete(socket));
    });
    server.on('secureConnection', () => counts.handshakes++);
    server.on('request', (req, res) => {
        if (req.httpVersionMajor !== 1) return;
        counts.http1++;
        if (mode === 'fallback' && req.url !== '/fallback') problems.push(req.url);
        res.writeHead(200, {
            'Content-Type': 'text/plain', 'Content-Length': Buffer.byteLength(req.url), Connection: 'close'
        });
        res.end(req.url);
    });
    const large = Buffer.alloc(256 * 1024, 'b');
    const upload = Buffer.alloc(256 * 1024, 'a');
    let firstReply, resumeFile, sendSmall, held, resetCode;
    function releaseUpload() {
        if (sendSmall && resumeFile) {
            sendSmall();
            resumeFile();
        }
    }
    server.on('stream', (stream, headers) => {
        const session = stream.session;
        if (!sessions.has(session)) sessions.set(session, { id: ++sessionId, last: 0, active: 0 });
        const state = sessions.get(session);
        if (stream.id <= state.last || !(stream.id & 1)) problems.push('invalid stream ID ' + stream.id);
        state.last = stream.id;
        counts.streams++;
        counts.max_active_per_session = Math.max(counts.max_active_per_session, ++state.active);
        stream.on('close', () => state.active--);
        stream.on('error', error => {
            if (stream.rstCode !== constants.NGHTTP2_REFUSED_STREAM && stream.rstCode !== constants.NGHTTP2_CANCEL)
                problems.push(error.message);
        });
        const path = headers[':path'];
        if (!benchmark) {
            if (!routes.has(path)) routes.set(path, []);
            routes.get(path).push([state.id, stream.id]);
        }
        if (path === '/refused' && routes.get(path).length === 1)
            return stream.close(constants.NGHTTP2_REFUSED_STREAM);
        if (path === '/reset') return stream.close(constants.NGHTTP2_CANCEL);
        if (path === '/close') return session.destroy();
        if (path === '/hold/a' || path === '/hold/b') {
            stream.respond({ ':status': 200, 'content-type': 'text/event-stream' });
            if (path === '/hold/a') stream.on('close', () => {
                resetCode = stream.rstCode;
                // Node can reject HEADERS processed with RST_STREAM before its close event.
                held.write('data: reset\n\n');
            });
            else held = stream;
            return;
        }
        if (path === '/resume') held.end('data: resumed\n\n');
        if (path === '/stall') return;
        if (path === '/events') {
            stream.respond({ ':status': 200, 'content-type': 'text/event-stream' });
            stream.write('data: o');
            setTimeout(() => {
                if (!stream.destroyed && !stream.closed) stream.end('ne\n\ndata: two\n\n');
            }, 10);
            return;
        }

        function reply(body) {
            if (stream.destroyed || stream.closed) return;
            stream.respond({ ':status': 200, 'content-type': 'text/plain', 'content-length': Buffer.byteLength(body) });
            if (path === '/goaway') session.goaway(constants.NGHTTP2_NO_ERROR, stream.id);
            stream.end(body);
        }
        if (['/user', '/order', '/product'].includes(path)) {
            const chunks = [];
            stream.on('data', chunk => chunks.push(chunk));
            stream.on('end', () => {
                const post = path === '/order';
                const body = Buffer.concat(chunks).toString();
                if (headers[':method'] !== (post ? 'POST' : 'GET') || body !== (post ? 'order=17' : ''))
                    problems.push('unexpected request for ' + path);
                const respond = () => {
                    stream.respond({ ':status': post ? 201 : 200, 'x-item': headers['x-item'], 'content-type': 'text/plain' });
                    stream.end(post ? body : path);
                };
                // Require two overlapping requests before releasing the first slot.
                if (firstReply === undefined) {
                    firstReply = respond;
                    return;
                }
                respond();
                firstReply?.();
                firstReply = null;
            });
        } else if (path === '/file') {
            const chunks = [];
            stream.on('data', chunk => {
                chunks.push(chunk);
                if (chunks.length === 1) {
                    stream.pause();
                    resumeFile = () => stream.resume();
                    releaseUpload();
                }
            });
            stream.on('end', () => {
                const bytes = Buffer.concat(chunks);
                const boundary = headers['content-type'].split('boundary=')[1];
                const end = bytes.indexOf('\r\n--' + boundary + '--');
                if (headers[':method'] !== 'POST' || !bytes.subarray(bytes.indexOf('\r\n\r\n') + 4, end).equals(file))
                    problems.push('multipart file mismatch');
                reply(path);
            });
        } else if (path === '/small') {
            sendSmall = () => reply(path);
            releaseUpload();
        } else if (path === '/upload' || path === '/window') {
            const chunks = [];
            stream.on('data', chunk => chunks.push(chunk));
            stream.on('end', () => {
                const body = Buffer.concat(chunks);
                const expected = path === '/window' ? upload.subarray(0, 65535) : upload;
                if (headers[':method'] !== 'POST' || !expected.equals(body)) problems.push('upload mismatch');
                reply(body);
            });
        } else if (path.startsWith('/echo/')) {
            setTimeout(() => reply(path), (9 - Number(path.slice(6))) * 10);
        } else {
            reply(path === '/large' ? large : path);
        }
    });
    server.listen(0, '127.0.0.1');
    await once(server, 'listening');
    try {
        const origin = (mode === 'clear' ? 'http' : 'https') + '://127.0.0.1:' + server.address().port;
        const child = spawn(resolve(driver), [mode, origin, cert, concurrency, steady],
                            { stdio: ['pipe', 'pipe', 'inherit'], timeout: 120000 });
        const done = once(child, 'close');
        const phases = [];
        for await (const line of createInterface({ input: child.stdout })) {
            if (!benchmark || !line.startsWith('{')) {
                console.error(line);
                continue;
            }
            const result = JSON.parse(line);
            phases.push({ ...result, mode, ...counts });
            counts = counters();
            if (result.phase === 'cold') child.stdin.end('\n');
        }
        const [code, signal] = await done;
        if (!benchmark || code !== 0)
            console.log(JSON.stringify({ mode, ...counts, offers, resetCode, routes: Object.fromEntries(routes) }));
        for (const phase of phases) console.log(JSON.stringify(phase));
        assert.equal(code, 0, mode + ' driver failed: ' + (signal ?? code));
        assert.deepEqual(problems, []);
        if (benchmark) {
            assert.deepEqual(phases.map(p => p.phase), ['cold', 'steady']);
            for (const p of phases) {
                const requests = p.phase === 'cold' ? +concurrency : +steady;
                assert.equal(p.http1, mode === 'h1' ? requests : 0);
                assert.equal(p.streams, mode === 'h1' ? 0 : requests);
                assert.equal(p.tcp, p.handshakes);
                assert.equal(p.tcp, mode === 'shared' ? Number(p.phase === 'cold') : requests);
            }
        } else if (mode === 'fallback' || mode === 'noalpn') {
            if (mode === 'fallback')
                assert.deepEqual(offers, [['h2', 'http/1.1'], ['h2', 'http/1.1'], ['h2', 'http/1.1'],
                                          ['h2'], ['h2', 'http/1.1'], ['http/1.1', 'h2'], ['http/1.1'], ['h2']]);
            assert.equal(counts.tcp, 8);
            assert.equal(counts.http1, 6);
        } else if (mode === 'auto') {
            assert.equal(counts.tcp, 3);
            assert.equal(counts.handshakes, 3);
            assert.equal(counts.http1, 0);
            assert.equal(counts.streams, 3);
        } else if (pinned) {
            assert.equal(counts.tcp, 1);
            assert.equal(counts.handshakes, mode === 'clear' ? 0 : 1);
            assert.equal(counts.http1, 0);
            assert.equal(counts.max_active_per_session, 2);
            const expected = ['/user', '/order', '/product'];
            if (mode === 'pinned') {
                expected.push('/file', '/small', '/hold/a', '/hold/b', '/resume', '/goaway');
                assert.equal(resetCode, constants.NGHTTP2_CANCEL);
            }
            if (mode === 'dropped') expected.push('/close');
            assert.deepEqual([...routes.keys()].sort(), expected.sort());
            assert.equal(counts.streams, expected.length);
        } else {
            assert.equal(counts.http1, 0);
            const echoes = [...routes].filter(([path]) => path.startsWith('/echo/'));
            assert.equal(echoes.length, 8);
            if (mode === 'cap') {
                assert.equal(counts.tcp, 2);
                assert.equal(counts.streams, 8);
                assert.equal(counts.max_active_per_session, 2);
            } else {
                const session = path => routes.get(path)[0][0];
                for (const [path] of echoes) assert.equal(session(path), session('/unified'));
                for (const path of ['/unified', '/upload', '/events', '/reset', '/goaway', '/fresh', '/close', '/recover'])
                    assert.equal(routes.get(path)?.length, 1, path);
                for (const path of ['/refused', '/large', '/stall'])
                    assert.equal(routes.get(path)?.length, 2, path);
                assert.notEqual(session('/goaway'), session('/fresh'));
                assert.notEqual(session('/close'), session('/recover'));
            }
        }
    } finally {
        server.close();
        for (const socket of sockets) socket.destroy();
    }
}

try {
    const config = join(dir, 'openssl.cnf');
    writeFileSync(config, '[req]\nprompt=no\ndistinguished_name=dn\nx509_extensions=ext\n' +
                          '[dn]\nCN=localhost\n[ext]\nsubjectAltName=IP:127.0.0.1,DNS:localhost\n');
    execFileSync('openssl', ['req', '-config', config, '-x509', '-newkey', 'rsa:2048', '-nodes',
                             '-days', '1', '-keyout', key, '-out', cert], { stdio: 'pipe' });
    const tls = { key: readFileSync(key), cert: readFileSync(cert) };
    writeFileSync(cert + '.bin', file);
    for (const mode of ['auto', 'fallback', 'noalpn', 'check', 'cap', 'clear', 'pinned', 'dropped', 'h1', 'isolated', 'shared'])
        await run(mode, tls);
    await testFrames(base => promisify(execFile)(resolve(driver), ['frames', base, cert, concurrency, steady], { timeout: 120000 }));
} finally {
    rmSync(dir, { recursive: true, force: true });
}
