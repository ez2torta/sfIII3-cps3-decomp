// worker.js: reads the ROMs with the repository's own Python tools (Pyodide) and fills the template disc. All here, nothing is sent.
import { loadPyodide } from './pyodide/pyodide.mjs';
import { putFile, scramble } from './disco.js';
import { dec6 } from './dec6.js';

const say = text => postMessage({ type: 'state', text });
const log = text => postMessage({ type: 'log', text });
let py, manifest, found;

let rom = null;
self.dec6Rom = view => { rom = view.toJs(); view.destroy?.(); };
self.dec6Run = (s, t, size) => {
    const out = new Uint8Array(size);
    return [dec6(rom, s, t, out), out];
};

async function fetched(path) {
    const r = await fetch(path);
    if (!r.ok) throw new Error(`no se pudo bajar ${path} (${r.status})`);
    return r;
}

async function unpacked(path) {
    const r = await fetched(path);
    // some servers say that a .gz is encoded, and then the browser has already opened it
    const data = new Uint8Array(await r.arrayBuffer());
    if (data[0] !== 0x1f || data[1] !== 0x8b) return data;
    return new Uint8Array(await new Response(new Blob([data]).stream().pipeThrough(new DecompressionStream('gzip'))).arrayBuffer());
}

async function hex(data) {
    return [...new Uint8Array(await crypto.subtle.digest('SHA-256', data))].map(b => b.toString(16).padStart(2, '0')).join('');
}

async function start() {
    if (py) return;
    say('Cargando Python…');
    manifest = await (await fetched('manifest.json')).json();
    py = await loadPyodide({ stdout: log, stderr: log });
    py.unpackArchive(await (await fetched('fuentes.zip')).arrayBuffer(), 'zip', { extractDir: '/repo' });
    py.runPython("import sys; sys.path.insert(0, '/repo')");
}

async function identify(files) {
    await start();
    say('Reconociendo los zips…');
    py.runPython("import shutil; shutil.rmtree('/in', True); shutil.rmtree('/roms', True)");
    py.FS.mkdir('/in');
    const given = [];
    for (let i = 0; i < files.length; i++) {
        py.FS.writeFile(`/in/${i}.zip`, new Uint8Array(await files[i].arrayBuffer()));
        given.push(`/in/${i}.zip`);
    }
    py.globals.set('manifest', py.toPy(manifest.sets));
    py.globals.set('given', py.toPy(given));
    found = JSON.parse(py.runPython("import armar, json; json.dumps(armar.identify(manifest, given, '/roms'))"));
    py.runPython("shutil.rmtree('/in', True)");
    postMessage({ type: 'found', missing: found });
}

async function build(meter) {
    const games = ['sfiii2', 'sfiii'].filter(g => found[g].length === 0);
    const name = Object.keys(manifest.variants).find(n => manifest.variants[n].games.join() === games.join() && manifest.variants[n].meter === meter);
    const v = manifest.variants[name];
    const began = Date.now();
    py.globals.set('extras', py.toPy(games));
    py.globals.set('say', t => say(`Preparando ${t}…`));
    py.runPython("armar.build('/repo', '/roms', '/out', list(extras), say)");
    const out = n => py.FS.readFile(`/out/${n}`);
    const made = { gfx: out('gfx.bin'), cg: out('cg-le.bin'), cgchar: out('cgchar-le.bin'), snd: out('snd-le.bin') };
    py.runPython("shutil.rmtree('/roms', True); shutil.rmtree('/out', True)");
    for (const [k, data] of Object.entries(made)) {
        if (await hex(data) !== v.sha[k]) throw new Error(`lo generado (${k}) no coincide con lo esperado: repórtalo`);
    }
    say('Armando la imagen del disco…');
    const dir = `plantillas/${name}`;
    const disc = await unpacked(`${dir}/disco.gz`);
    const program = await unpacked(`${dir}/programa.gz`);
    const chars = await unpacked(`${dir}/chars.gz`);
    program.set(made.cg, v.patch.cg);
    program.set(made.snd, v.patch.snd);
    const cgall = new Uint8Array(made.cgchar.length + chars.length);
    cgall.set(made.cgchar);
    cgall.set(chars, made.cgchar.length);
    for (const [file, data] of [['1ST_READ.BIN', scramble(program)], ['CGCHAR.BIN', cgall], ['GFX.BIN', made.gfx]]) {
        if (data.length !== v.files[file].size) throw new Error(`${file} no tiene el tamaño esperado`);
        putFile(disc, v.files[file].at, data);
    }
    say('Comprobando…');
    const same = await hex(disc) === v.result;
    log(`Tiempo: ${Math.round((Date.now() - began) / 1000)} s`);
    postMessage({ type: 'done', disc: new Blob([disc], { type: 'application/octet-stream' }), same });
}

let queue = Promise.resolve();
onmessage = ({ data: m }) => {
    queue = queue.then(() => m.type === 'identify' ? identify(m.files) : build(m.meter)).catch(e => postMessage({ type: 'error', text: String(e.message || e) }));
};
