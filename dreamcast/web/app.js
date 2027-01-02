// app.js: the page. The work is done in worker.js.
const $ = id => document.getElementById(id);
const NAMES = { sfiii3: '3rd Strike (sfiii3)', sfiii3nr1: '3rd Strike, programa 990512 (sfiii3nr1)',
    sfiii2: '2nd Impact (sfiii2), opcional', sfiii: 'New Generation (sfiii), opcional' };
const worker = new Worker('worker.js', { type: 'module' });
let files = [], url = null, meter = false, building = false, built = false;

function state(text, cls = '') {
    $('estado').textContent = text;
    $('estado').className = cls;
}

function log(text) {
    $('registro').textContent += text + '\n';
    $('registro').scrollTop = 1e9;
}

worker.onmessage = ({ data: m }) => {
    if (m.type === 'log') {
        log(m.text);
    } else if (m.type === 'state') {
        state(m.text);
    } else if (m.type === 'found') {
        $('juegos').innerHTML = '';
        for (const [set, missing] of Object.entries(m.missing)) {
            const row = $('juegos').insertRow();
            row.insertCell().textContent = NAMES[set];
            const cell = row.insertCell();
            const optional = set === 'sfiii2' || set === 'sfiii';
            cell.textContent = missing.length === 0 ? 'completo' : `faltan ${missing.length} chips (${missing.slice(0, 3).join(', ')}…)` +
                (optional ? ': se arma sin esto' : '');
            cell.className = missing.length === 0 ? 'bien' : optional ? '' : 'mal';
        }
        const ready = m.missing.sfiii3.length === 0 && m.missing.sfiii3nr1.length === 0;
        if (building) return;       // read again for a second disc
        $('armar').disabled = !ready;
        state(ready ? 'Listo para armar.' : 'Faltan los zips obligatorios.', ready ? 'bien' : 'mal');
    } else if (m.type === 'done') {
        url = URL.createObjectURL(m.disc);
        $('bajar').href = url;
        $('bajar').download = meter ? 'sf3-3rdstrike-beta-medidor.cdi' : 'sf3-3rdstrike-beta.cdi';
        $('bajar').hidden = false;
        state(m.same ? 'Disco armado y comprobado: idéntico al de referencia.' : 'Disco armado, pero NO es idéntico al de referencia: repórtalo.', m.same ? 'bien' : 'mal');
        building = false;
        built = true;       // the other disc, with or without the meter, can be made next
        $('armar').disabled = false;
        $('archivos').disabled = false;
        $('medidor').disabled = false;
    } else if (m.type === 'error') {
        state('Falló: ' + m.text, 'mal');
        building = false;
        built = true;
        $('armar').disabled = false;
        $('archivos').disabled = false;
        $('medidor').disabled = false;
    }
};
worker.onerror = e => state('Falló: ' + e.message, 'mal');

function take(list) {
    if ($('archivos').disabled) return;
    // added to those already there: one may bring them one at a time
    built = false;
    files = [...files.filter(f => ![...list].some(g => g.name === f.name)), ...list];
    $('bajar').hidden = true;
    $('armar').disabled = true;
    worker.postMessage({ type: 'identify', files });
}

$('archivos').onchange = e => take(e.target.files);
$('soltar').ondragover = e => { e.preventDefault(); $('soltar').classList.add('encima'); };
$('soltar').ondragleave = () => $('soltar').classList.remove('encima');
$('soltar').ondrop = e => { e.preventDefault(); $('soltar').classList.remove('encima'); take(e.dataTransfer.files); };
$('armar').onclick = () => {
    $('armar').disabled = true;
    $('archivos').disabled = true;
    $('registro').textContent = '';
    if (url) URL.revokeObjectURL(url);
    meter = $('medidor').checked;
    building = true;
    $('bajar').hidden = true;
    if (built) worker.postMessage({ type: 'identify', files });     // the worker forgets the ROMs after each disc
    $('medidor').disabled = true;
    worker.postMessage({ type: 'build', meter });
};
