// Stand-in for the device: the same API as src/core/wifi/webInterface.cpp over a local folder.
const http = require('http'), fs = require('fs'), path = require('path');
const page = f => fs.readFileSync(path.join(__dirname, '../../embedded_resources/web_interface', f));
module.exports = function start(root, opt = {}) {
  const state = {freeBytes: 1e9, slow: 0, failUpload: false, screen: Buffer.alloc(0), commands: [], set: [], settings: require('./settings.json').items, ...opt};
  const real = p => path.join(root, p);
  const unique = p => {
    const e = path.extname(p), b = p.slice(0, p.length - e.length);
    let r = p;
    for (let i = 2; fs.existsSync(real(r)); i++) r = `${b} (${i})${e}`;
    return r;
  };
  const srv = http.createServer((q, s) => {
    const u = new URL(q.url, 'http://x'), g = k => u.searchParams.get(k);
    const send = (c, t, h = {'Content-Type': 'text/plain'}) => { s.writeHead(c, h); s.end(t); };
    const authed = /BRUCESESSION=ok/.test(q.headers.cookie || '');
    const body = fn => { const a = []; q.on('data', d => a.push(d)); q.on('end', () => fn(Buffer.concat(a))); };
    if (u.pathname == '/') {
      if (g('k') == 'KEY') return send(302, '', {Location: '/', 'Set-Cookie': 'BRUCESESSION=ok; Path=/'});
      return send(200, page(authed ? 'index.html' : 'login.html'), {'Content-Type': 'text/html; charset=utf-8'});
    }
    if (u.pathname == '/login') return body(b => {
      const f = new URLSearchParams(b.toString()), ok = f.get('username') == 'admin' && f.get('password') == 'bruce';
      send(302, '', ok ? {Location: '/', 'Set-Cookie': 'BRUCESESSION=ok; Path=/'} : {Location: '/?failed'});
    });
    if (!authed) return send(401, 'Login required');
    const p = g('p') || '';
    if (u.pathname == '/api/info') return send(200, JSON.stringify({version: '1.17', battery: 85, heap: 140000, sd: [32e9 - state.freeBytes, 32e9], littlefs: [1e5, 3e6], ap: false}));
    if (u.pathname == '/api/list') {
      if (!fs.existsSync(real(p))) return send(404, 'No such folder');
      return send(200, JSON.stringify({items: fs.readdirSync(real(p)).map(n => { const st = fs.statSync(real(p + '/' + n)); return [n, st.isDirectory() ? -1 : st.size]; })}));
    }
    if (u.pathname == '/api/file') return fs.existsSync(real(p)) ? send(200, fs.readFileSync(real(p)), {'Content-Type': 'text/plain; charset=utf-8'}) : send(404, 'No such file');
    if (u.pathname == '/api/upload') return body(b => setTimeout(() => {
      if (state.failUpload) { state.failUpload = false; return send(507, 'Cannot write, the card may be full'); }
      const to = g('replace') ? p : unique(p);
      fs.mkdirSync(path.dirname(real(to)), {recursive: true});
      fs.writeFileSync(real(to), b);
      send(200, JSON.stringify({path: to}));
    }, state.slow));
    if (u.pathname == '/api/op') {
      const o = g('op'), to = g('to');
      if (o == 'mkdir') { if (fs.existsSync(real(p))) return send(409, 'This name is already taken'); fs.mkdirSync(real(p), {recursive: true}); }
      if (o == 'move') { if (fs.existsSync(real(to))) return send(409, 'This name is already taken'); fs.renameSync(real(p), real(to)); }
      if (o == 'delete') { fs.rmSync(real(p), {recursive: true}); return send(202, 'started'); }
      return send(200, 'ok');
    }
    if (u.pathname == '/api/job' || u.pathname == '/api/login') return send(200, 'ok');
    if (u.pathname == '/api/settings' && q.method == 'GET') return send(200, JSON.stringify({items: state.settings}));
    if (u.pathname == '/api/settings') return body(b => {
      const f = new URLSearchParams(b.toString()), k = f.get('k'), v = f.get('v'), i = state.settings.find(i => i.k == k);
      state.set.push([k, v]);
      if (i?.t == 'secret' && v.length < i.min) return send(400, 'The password needs at least 8 characters');
      if (i && 'v' in i) i.v = typeof i.v == 'number' ? +v : typeof i.v == 'boolean' ? v == '1' : v;
      if (i?.t == 'forget') i.n = i.n.filter(n => n != v);
      send(200, 'ok');
    });
    if (u.pathname == '/getscreen') return send(200, state.screen);
    if (u.pathname == '/cm') return body(b => { state.commands.push(new URLSearchParams(b.toString()).get('cmnd')); send(200, 'command queued'); });
    send(404, 'Not found');
  });
  return new Promise(d => srv.listen(0, () => d({url: 'http://localhost:' + srv.address().port, state, close: () => srv.close()})));
};
