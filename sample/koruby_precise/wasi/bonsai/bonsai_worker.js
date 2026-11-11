// Runs koruby.wasm on the posted source.
//   mode "dump": --dump-ast; the bonsai dump comes back on stdout (KORUBY_BONSAI_DUMP=-).
//   mode "run":  runs it with KORUBY_BONSAI_TRACE=period; stderr carries the tree, then "#S id ..." sample
//                lines and "#E".  Samples and program output stream back in ~30 ms batches while it runs.
//   files: { "dir/name": Uint8Array } is mounted read-only-ish at "." (optcarrot's ROM).
import { WASI, File, Directory, OpenFile, PreopenDirectory, ConsoleStdout, WASIProcExit } from '../demo/shim/index.js';

function preopen(files) {
  const root = new Map();
  for (const [path, bytes] of Object.entries(files || {})) {
    const parts = path.split('/'); let dir = root;
    for (const d of parts.slice(0, -1)) { if (!dir.has(d)) dir.set(d, new Directory(new Map())); dir = dir.get(d).contents; }
    dir.set(parts[parts.length - 1], new File(bytes));
  }
  return new PreopenDirectory('.', root);
}
function start(mod, args, env, onOut, onErr, files) {
  const fds = [new OpenFile(new File([])), ConsoleStdout.lineBuffered(onOut), ConsoleStdout.lineBuffered(onErr), preopen(files)];
  const wasi = new WASI(args, env, fds, { debug: false });
  return WebAssembly.instantiate(mod, { wasi_snapshot_preview1: wasi.wasiImport }).then(inst => {
    try { return wasi.start(inst); }
    catch (e) { if (e instanceof WASIProcExit) return e.code; throw e; }
  });
}

onmessage = async (ev) => {
  const { mode, mod, code, period, files } = ev.data;
  if (mode === 'dump') {
    const out = [], err = [];
    try {
      const rc = await start(mod, ['koruby', '--dump-ast', '-e', code], ['KORUBY_BONSAI_DUMP=-'], l => out.push(l), l => err.push(l));
      postMessage({ out: out.join('\n'), err: err.join('\n'), rc });
    } catch (e) { postMessage({ out: '', err: err.concat(String(e)).join('\n'), rc: -1 }); }
    return;
  }
  let tree = [], treeSent = false, samples = [], out = [], err = [], last = performance.now();
  const flush = (force) => {
    const now = performance.now();
    if (!force && now - last < 30) return;
    last = now;
    if (!samples.length && !out.length && !err.length) return;
    const s = Int32Array.from(samples);
    postMessage({ samples: s, out, err }, [s.buffer]);
    samples = []; out = []; err = [];
  };
  const sendTree = () => { if (!treeSent) { treeSent = true; postMessage({ tree: tree.join('\n') }); tree = null; } };
  const onErr = l => {
    if (!treeSent && (l.startsWith('# koruby bonsai') || l.startsWith('n\t') || l.startsWith('f\t'))) { tree.push(l); return; }
    if (l.startsWith('#S')) { sendTree(); const f = l.split(' '); for (let i = 1; i < f.length; i++) samples.push(+f[i]); }
    else if (l === '#E') sendTree();
    else err.push(l);
    flush(false);
  };
  try {
    const rc = await start(mod, ['koruby', '-e', code], [`KORUBY_BONSAI_TRACE=${period}`], l => { out.push(l); flush(false); }, onErr, files);
    if (tree && tree.length) sendTree();
    flush(true);
    postMessage({ done: true, rc });
  } catch (e) {
    flush(true);
    postMessage({ done: true, rc: -1, error: String(e) });
  }
};
