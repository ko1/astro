// Runs koruby.wasm on the posted source.
//   mode "dump": --dump-ast; the bonsai dump comes back on stdout (KORUBY_BONSAI_DUMP=-).
//   mode "run":  runs it with KORUBY_BONSAI_TRACE=period; stderr carries the tree, then "#S id ..." sample
//                lines and "#E".  Samples and program output stream back in ~30 ms batches while it runs.
//                A tree parsed while it runs (eval, require) comes as a "g" line and its n/f lines, a dropped one
//                as a "d" line; both go out as their own messages, after the samples before them.
//   files: { "dir/name": Uint8Array or string } is mounted read-only-ish at "." (optcarrot's ROM).
//   /dev/null is there too, as an empty file.
//   script: the code is put at this path and run as a file (its __FILE__ can be read or loaded), with argv after it.
//   env: ["NAME=value"] added to the run's environment (RUBYLIB=lib for a TRICK entry with a bundled gem).
import { WASI, File, Directory, OpenFile, PreopenDirectory, ConsoleStdout, WASIProcExit } from '../demo/shim/index.js';

function preopen(files) {
  const root = new Map();
  for (const [path, bytes] of Object.entries(files || {})) {
    const parts = path.split('/'); let dir = root;
    for (const d of parts.slice(0, -1)) { if (!dir.has(d)) dir.set(d, new Directory(new Map())); dir = dir.get(d).contents; }
    dir.set(parts[parts.length - 1], new File(typeof bytes === 'string' ? new TextEncoder().encode(bytes) : bytes));
  }
  return new PreopenDirectory('.', root);
}
function start(mod, args, env, onOut, onErr, files) {
  const fds = [new OpenFile(new File([])), ConsoleStdout.lineBuffered(onOut), ConsoleStdout.lineBuffered(onErr), preopen(files),
               new PreopenDirectory('/dev', new Map([['null', new File([])]]))];
  const wasi = new WASI(args, env, fds, { debug: false });
  return WebAssembly.instantiate(mod, { wasi_snapshot_preview1: wasi.wasiImport }).then(inst => {
    try { return wasi.start(inst); }
    catch (e) { if (e instanceof WASIProcExit) return e.code; throw e; }
  });
}

onmessage = async (ev) => {
  const { mode, mod, code, period, script, argv } = ev.data, env = ev.data.env || [];
  const prog = script ? [script, ...(argv || [])] : ['-e', code];
  const files = script ? { ...ev.data.files, [script]: code } : ev.data.files;
  if (mode === 'dump') {
    const out = [], err = [];
    try {
      const rc = await start(mod, ['koruby', '--dump-ast', ...(script ? [script] : prog)], ['KORUBY_BONSAI_DUMP=-', ...env], l => out.push(l), l => err.push(l), files);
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
  let graft = null;   // { base, site, n, left, file, lines } while its n/f lines come in
  const endGraft = () => { if (graft) { postMessage({ graft }); graft = null; } };
  const onErr = l => {
    if (!treeSent && (l.startsWith('# koruby bonsai') || l.startsWith('n\t') || l.startsWith('f\t'))) { tree.push(l); return; }
    if (graft && (l.startsWith('n\t') || l.startsWith('f\t'))) { graft.lines.push(l); return; }
    endGraft();
    if (l.startsWith('#S')) { sendTree(); const f = l.split(' '); for (let i = 1; i < f.length; i++) samples.push(+f[i]); }
    else if (l.startsWith('g\t') || l.startsWith('d\t')) {
      sendTree(); flush(true);   // the samples before it refer to the tree without it
      const f = l.split('\t');
      if (f[0] === 'd') postMessage({ drop: { base: +f[1], n: +f[2] } });
      else graft = { base: +f[1], site: +f[2], n: +f[3], left: +f[4], file: f.slice(5).join('\t'), lines: [] };
      return;
    }
    else if (l === '#E') sendTree();
    else err.push(l);
    flush(false);
  };
  try {
    const rc = await start(mod, ['koruby', ...prog], [`KORUBY_BONSAI_TRACE=${period}`, ...env], l => { out.push(l); flush(false); }, onErr, files);
    if (tree && tree.length) sendTree();
    endGraft(); flush(true);
    postMessage({ done: true, rc });
  } catch (e) {
    endGraft(); flush(true);
    postMessage({ done: true, rc: -1, error: String(e) });
  }
};
