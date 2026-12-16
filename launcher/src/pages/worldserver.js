// Co-op page (World Server / Co-op v3): Host a shared persistent world on this PC, create or copy a solo save, manage backups, Console, and Join saved worlds.
import './worldserver.css';
import { api } from '../api.js';
import { t } from '../i18n.js';
import { size as formatBytes } from './backups.js';
import { errText, esc, field, group, icon, row, segmented, select, toast } from '../ui.js';
import {
  DEFAULT_PORT, MAX_PLAYERS, formatConnectAddress, isServerReady, normalizeWorldName,
  PUBLIC_WORLD_RELAY, entryUsesRelay, newServerId, parseMaxPlayers, parsePort, relayOrPublic,
  validateHostSettings, validateServerEntry,
} from '../world-server-model.js';

const POLL_MS = 1500;
const READY_WAIT_MS = 180000;

function formatBackupStamp(name) {
  const m = /^(\d{4})(\d{2})(\d{2})-(\d{2})(\d{2})(\d{2})/.exec(String(name ?? ''));
  if (!m) return String(name ?? '');
  return `${m[1]}-${m[2]}-${m[3]} ${m[4]}:${m[5]}:${m[6]}`;
}

export async function render(el, ctx) {
  let config = await api.getConfig();
  let worlds = await api.worldServerWorlds().catch(() => []);
  let hasStarter = await api.worldServerHasStarter().catch(() => false);
  let status = await api.worldServerStatus({ tailLines: 120 }).catch(() => ({
    running: false, ready: false, port: DEFAULT_PORT, worldDir: '', logPath: '', exitCode: null, logTail: [],
  }));

  let tab = 'host';
  let host = {
    world_dir: config.world_host?.world_dir || (status.running && status.worldDir ? status.worldDir : '') || (worlds[0]?.path ?? ''),
    port: config.world_host?.port || DEFAULT_PORT,
    password: config.world_host?.password || '',
    max_players: config.world_host?.max_players || MAX_PLAYERS,
    mode: config.world_host?.mode || 'relay',
    relay: config.world_host?.relay || '',
    server_id: config.world_host?.server_id || newServerId(),
  };
  let servers = Array.isArray(config.world_servers) ? config.world_servers.map((s) => ({ ...s })) : [];
  let backups = host.world_dir ? await api.worldServerBackups({ worldDir: host.world_dir }).catch(() => []) : [];
  let advOpen = false;
  let createOpen = worlds.length === 0 && !host.world_dir;
  let createMode = 'fresh';
  let createName = '';
  let createSource = '';
  let addForm = {
    mode: 'relay',
    name: '',
    address: '',
    port: String(DEFAULT_PORT),
    password: '',
    relay: '',
    server_id: '',
  };
  let addError = '';
  let editingId = null;
  let busy = false;
  let backingUp = false;
  let joiningId = null;
  let joiningWhenReady = false;
  let stopRequested = false;
  let destroyed = false;

  function selectedWorldNeedsInit() {
    if (!host.world_dir) return false;
    const match = worlds.find((w) => w.path === host.world_dir);
    return Boolean(match && !match.has_save);
  }

  function updateLogView(logTail) {
    const logEl = el.querySelector('#ws-log');
    if (!logEl) return;
    const atBottom = logEl.scrollHeight - logEl.scrollTop - logEl.clientHeight < 24;
    logEl.textContent = logTail.length ? logTail.join('\n') : t('No log output yet.');
    if (atBottom) logEl.scrollTop = logEl.scrollHeight;
  }

  async function refreshBackups() {
    if (!host.world_dir) {
      backups = [];
      return;
    }
    backups = await api.worldServerBackups({ worldDir: host.world_dir }).catch(() => []);
  }

  async function persistConfig() {
    const safeHost = {
      ...host,
      port: parsePort(host.port, DEFAULT_PORT) ?? DEFAULT_PORT,
      max_players: parseMaxPlayers(host.max_players, MAX_PLAYERS) ?? MAX_PLAYERS,
    };
    config = { ...config, world_host: safeHost, world_servers: servers.map((s) => ({ ...s })) };
    await api.saveConfig({ config });
  }

  function hostErrorText(code) {
    if (code === 'no_world') return t('Choose or create a world folder first');
    if (code === 'bad_port') return t('Port must be between 1 and 65535');
    if (code === 'bad_max_players') return t('Max players must be between 1 and 4');
    if (code === 'bad_server_id') return t('Server ID must be 1 to 32 letters, numbers, hyphens or underscores.');
    return '';
  }

  function entryErrorText(code) {
    if (code === 'no_name') return t('Enter a world name');
    if (code === 'no_address') return t('Enter a server address');
    if (code === 'bad_port') return t('Port must be between 1 and 65535');
    if (code === 'bad_server_id') return t('Server ID must be 1 to 32 letters, numbers, hyphens or underscores.');
    return '';
  }

  async function copyWithFeedback(btn, text, okMsg) {
    try {
      await navigator.clipboard.writeText(text);
      if (btn) {
        const orig = btn.innerHTML;
        btn.innerHTML = `${icon('check')}${esc(t('Copied!'))}`;
        btn.disabled = true;
        setTimeout(() => {
          if (!destroyed && btn.isConnected) {
            btn.innerHTML = orig;
            btn.disabled = false;
          }
        }, 1800);
      }
      if (okMsg) toast(okMsg, 'ok');
    } catch {
      toast(t('Could not copy to clipboard'), 'error');
    }
  }

  async function refreshStatus() {
    if (destroyed) return;
    const next = await api.worldServerStatus({ tailLines: 120 }).catch(() => null);
    if (!next || destroyed) return;
    const wasRunning = status.running;
    const wasReady = status.ready;
    const prevExit = status.exitCode;
    status = next;
    updateLogView(status.logTail);
    let worldsChanged = false;
    if (!status.running && selectedWorldNeedsInit()) {
      const updated = await api.worldServerWorlds().catch(() => null);
      if (updated && !destroyed) {
        const prevSave = worlds.find((w) => w.path === host.world_dir)?.has_save;
        const nextSave = updated.find((w) => w.path === host.world_dir)?.has_save;
        worlds = updated;
        worldsChanged = prevSave !== nextSave;
      }
    }
    if (wasRunning !== status.running || wasReady !== status.ready || prevExit !== status.exitCode || worldsChanged) {
      if (wasRunning && !status.running) await refreshBackups();
      draw();
    }
  }

  const pollTimer = setInterval(refreshStatus, POLL_MS);
  // the page's cleanup is render()'s return value (main.js runs it on leave); ctx has no onLeave
  const dispose = () => {
    destroyed = true;
    clearInterval(pollTimer);
  };

  function statusBadge() {
    if (status.running && status.ready) {
      return `<span class="chip ok"><span class="dot"></span>${esc(t('Server ready'))}</span>`;
    }
    if (status.running) {
      return `<span class="chip">${icon('loader-circle', 'spin')}${esc(t('Server starting'))}</span>`;
    }
    if (!host.world_dir) {
      return `<span class="chip">${esc(t('No world selected'))}</span>`;
    }
    if (selectedWorldNeedsInit()) {
      return `<span class="chip">${icon('info')}${esc(t('Needs one-time setup'))}</span>`;
    }
    const exitChip = status.exitCode && status.exitCode !== 0
      ? `<span class="chip danger">${icon('circle-alert')}${esc(t('Stopped with code {code}', { code: status.exitCode }))}</span>`
      : '';
    return `<span class="chip">${esc(t('Server stopped'))}</span>${exitChip}`;
  }

  function shareCardHtml() {
    const isDirect = host.mode === 'direct';
    if (!isDirect) {
      const sid = host.server_id || '';
      return `
        <div class="ws-share-card glass">
          <div class="ws-share-info">
            <span class="ws-share-label">${esc(t('Share with friends (Relay — no router setup)'))}</span>
            <span class="ws-share-code">${icon('globe')}<span>${esc(sid || t('Enter a Server ID below'))}</span></span>
            <span class="ws-share-hint">${esc(t('Friends open Co-op, choose Join a world, pick Relay, and enter this Server ID (plus your password if you set one).'))}</span>
          </div>
          <div class="ws-actions">
            <button class="btn sm" data-act="copy-sid" ${sid ? '' : 'disabled'}>${icon('copy')}${esc(t('Copy ID'))}</button>
            <button class="btn sm" data-act="copy-share" ${sid ? '' : 'disabled'}>${icon('link')}${esc(t('Copy details'))}</button>
            <button class="btn quiet sm" data-act="regen-sid" ${status.running ? 'disabled' : ''} title="${esc(t('Generate a new random Server ID'))}">${icon('refresh-cw')}${esc(t('New ID'))}</button>
          </div>
        </div>`;
    }
    return `
      <div class="banner warn">
        ${icon('triangle-alert')}
        <div class="grow">
          <strong>${esc(t('Direct connect (UDP port {port})', { port: host.port }))}</strong>
          <div>${esc(t('Forward UDP port {port} on your router so friends can reach your PC, or switch back to Relay for zero setup.', { port: host.port }))}</div>
        </div>
        <button class="btn sm" data-act="copy-share">${icon('copy')}${esc(t('Copy port'))}</button>
      </div>`;
  }

  function hostHtml() {
    const needsInit = selectedWorldNeedsInit();
    const worldItems = [
      { value: '', label: t('Select a world') },
      ...worlds.map((w) => ({
        value: w.path,
        label: w.has_save ? w.name : `${w.name} (${t('needs setup')})`,
      })),
    ];
    if (host.world_dir && !worlds.some((w) => w.path === host.world_dir)) {
      worldItems.push({ value: host.world_dir, label: host.world_dir });
    }

    const isFresh = createMode !== 'copy';
    const createPanel = (!status.running && createOpen) ? `
      <div class="ws-create-box">
        <div class="ws-create-head">
          <strong>${esc(t('Create a world'))}</strong>
          ${segmented('ws-create-mode', [
            { value: 'fresh', label: t('Fresh new world') },
            { value: 'copy', label: t('Copy solo save') },
          ], isFresh ? 'fresh' : 'copy', { label: t('How to start your world'), disabled: busy })}
        </div>
        <div class="ws-create-grid">
          <label class="form-field">
            <span>${esc(t('World name'))}</span>
            ${field('ws-create-name', createName, t('My Island'), { disabled: busy })}
          </label>
        </div>
        <p class="ws-create-hint">${esc(isFresh
          ? (hasStarter
            ? t('Creates a brand-new island ready to host right away. No single-player save needed — your solo save is never touched.')
            : t('Creates a brand-new island with no single-player save needed. After creating, click Set up fresh world once to generate the island (your solo save is never touched).'))
          : t('Duplicates your single-player save into a separate co-op world. Your original solo save is never modified.'))}</p>
        <div class="ws-actions">
          ${isFresh ? `
            <button class="btn primary sm" data-act="create-new" ${busy ? 'disabled' : ''}>${icon('plus')}${esc(t('Create fresh world'))}</button>
          ` : `
            <button class="btn primary sm" data-act="create-from-current" ${busy ? 'disabled' : ''}>${icon('upload')}${esc(t('Copy my single-player save'))}</button>
            <button class="btn sm" data-act="create-from-pick" ${busy ? 'disabled' : ''}>${icon('folder-open')}${esc(t('Choose another save folder…'))}</button>
          `}
        </div>
        <div class="ws-create-foot">
          <span class="faint">${esc(t('Already have a world folder on disk?'))}</span>
          <button class="btn quiet sm" data-act="pick-world" ${status.running || busy ? 'disabled' : ''}>${icon('folder-open')}${esc(t('Browse…'))}</button>
        </div>
      </div>` : '';

    const newest = backups[0];
    const backupSummary = newest
      ? t('{count} backups · newest {when} ({size})', {
          count: backups.length,
          when: formatBackupStamp(newest.name),
          size: formatBytes(newest.bytes),
        })
      : t('No backups yet');

    const backupsRow = host.world_dir ? `
      <div class="row-item">
        <div class="row-label ws-backup-meta">
          <span>${esc(t('World backups'))}</span>
          <small>${esc(backupSummary)}</small>
        </div>
        <div class="row-control">
          <div class="ws-actions">
            <button class="btn sm" data-act="backup-now" ${backingUp || busy ? 'disabled' : ''}>${icon('save')}${esc(backingUp ? t('Backing up...') : t('Back up now'))}</button>
            <button class="btn quiet sm" data-act="open-backups" ${backups.length ? '' : 'disabled'}>${icon('folder-open')}${esc(t('Open backups'))}</button>
          </div>
        </div>
      </div>` : '';

    const isDirect = host.mode === 'direct';
    const playerOpts = [1, 2, 3, 4].map((n) => ({
      value: String(n),
      label: n === 1 ? t('1 player') : t('{count} players', { count: n }),
    }));

    const consolePanel = (status.running || status.logTail.length) ? `
      <div class="ws-console glass">
        <div class="ws-head">
          <strong>${esc(t('Server console'))}</strong>
          <div class="ws-actions">
            <button class="btn sm" data-cmd="list" ${status.running ? '' : 'disabled'}>${icon('users')}${esc(t('Players'))}</button>
            <button class="btn sm" data-cmd="save" ${status.running ? '' : 'disabled'}>${icon('save')}${esc(t('Save'))}</button>
            <button class="btn sm" data-cmd="backup" ${status.running ? '' : 'disabled'}>${icon('file-archive')}${esc(t('Backup'))}</button>
            <button class="btn sm" data-cmd="gather-logs" ${status.running ? '' : 'disabled'}>${icon('file-text')}${esc(t('Gather logs'))}</button>
            <button class="btn quiet sm" data-act="copy-log">${icon('copy')}${esc(t('Copy log'))}</button>
          </div>
        </div>
        <pre class="ws-log selectable" id="ws-log">${esc(status.logTail.length ? status.logTail.join('\n') : t('No log output yet.'))}</pre>
        <div class="ws-console-input">
          <input class="input mono" id="ws-cmd-input" type="text" placeholder="${esc(t('Type a console command (for example: help, list, save, backup)'))}" ${status.running ? '' : 'disabled'} autocomplete="off" spellcheck="false" />
          <button class="btn sm" data-act="send-cmd" ${status.running ? '' : 'disabled'}>${icon('send')}${esc(t('Send'))}</button>
        </div>
      </div>` : '';

    return `
      <div class="ws-section">
        <div class="ws-status-card glass">
          <div class="ws-status-meta">${statusBadge()}</div>
          <div class="ws-actions">
            ${status.running ? `
              <button class="btn primary" data-act="join-local" ${status.ready && !busy && !joiningWhenReady ? '' : 'disabled'}>${icon(joiningWhenReady ? 'loader-circle' : 'play', joiningWhenReady ? 'spin' : '')}${esc(joiningWhenReady ? t('Joining...') : t('Join world'))}</button>
              <button class="btn danger" data-act="stop" ${busy ? 'disabled' : ''}>${icon('square')}${esc(busy ? t('Stopping...') : t('Stop server'))}</button>
            ` : needsInit ? `
              <button class="btn primary" data-act="init-world" ${busy ? 'disabled' : ''}>${icon(busy ? 'loader-circle' : 'play', busy ? 'spin' : '')}${esc(busy ? t('Launching...') : t('Set up fresh world'))}</button>
            ` : `
              <button class="btn primary" data-act="start-join" ${busy || !host.world_dir ? 'disabled' : ''}>${icon(busy ? 'loader-circle' : 'play', busy ? 'spin' : '')}${esc(busy ? t('Starting...') : t('Start & Join'))}</button>
              <button class="btn" data-act="start" ${busy || !host.world_dir ? 'disabled' : ''}>${esc(t('Start server'))}</button>
            `}
          </div>
        </div>
        ${!status.running && needsInit ? `
        <div class="banner info">
          ${icon('info')}
          <div class="grow">
            <strong>${esc(t('One-time fresh world setup'))}</strong>
            <div>${esc(t('1. Click Set up fresh world above to launch the game into this isolated world (your single-player save is never touched). 2. Pick your language and play until you arrive on the island. 3. Close the game — Start & Join will unlock automatically.'))}</div>
          </div>
        </div>` : ''}
        ${joiningWhenReady ? `<div class="banner info">${icon('loader-circle', 'spin')}<div class="grow">${esc(t('Waiting for the world server to finish starting before joining...'))}</div></div>` : ''}
        ${group(t('World'), [`
          ${row(t('Selected world'), `
            <div class="ws-world-picker">
              ${select('ws-world-select', worldItems, host.world_dir, { disabled: status.running })}
              ${host.world_dir ? `<button class="btn quiet sm" data-act="open-world" title="${esc(t('Open world folder'))}" aria-label="${esc(t('Open world folder'))}">${icon('folder-open')}</button>` : ''}
              ${createOpen && worlds.length > 0
                ? `<button class="btn quiet sm" data-act="close-create" ${busy ? 'disabled' : ''}>${esc(t('Cancel'))}</button>`
                : `<button class="btn primary sm" data-act="open-create" ${status.running || createOpen ? 'disabled' : ''}>${icon('plus')}${esc(t('Create world'))}</button>`}
            </div>
          `)}
          ${createPanel}
          ${backupsRow}
        `])}
        ${shareCardHtml()}
        ${group(t('Server settings'), [`
          ${row(t('Connection mode'), segmented('ws-host-mode', [
            { value: 'relay', label: t('Relay (Recommended)') },
            { value: 'direct', label: t('Direct connect') },
          ], isDirect ? 'direct' : 'relay', { label: t('Connection mode'), disabled: status.running }))}
          ${!isDirect
            ? row(t('Server ID'), field('ws-server-id', host.server_id, 'my-island', { mono: true, disabled: status.running }))
            : row(t('UDP Port'), field('ws-port', String(host.port), String(DEFAULT_PORT), { mono: true, disabled: status.running }))}
          ${row(t('Password'), field('ws-password', host.password, t('Optional (leave blank for none)'), { disabled: status.running }))}
          ${row(t('Max players'), select('ws-max-players', playerOpts, String(host.max_players), { disabled: status.running }))}
        `])}
        ${!isDirect ? `
        <details class="ws-adv" id="ws-adv"${advOpen ? ' open' : ''}>
          <summary>${icon('chevron-right')}${esc(t('Advanced network settings'))}</summary>
          <div class="ws-adv-body">
            ${group(t('Advanced'), [
              row(t('Custom relay address'), field('ws-relay', host.relay, PUBLIC_WORLD_RELAY, { mono: true, disabled: status.running })),
              row(t('Local UDP port'), field('ws-port', String(host.port), String(DEFAULT_PORT), { mono: true, disabled: status.running })),
            ])}
          </div>
        </details>` : ''}
        ${consolePanel}
      </div>`;
  }

  function joinHtml() {
    const items = servers.length
      ? servers.map((s) => {
          const usesRelay = entryUsesRelay(s);
          const customRelay = usesRelay && s.relay && s.relay.trim() && s.relay.trim() !== PUBLIC_WORLD_RELAY;
          const subtitle = usesRelay
            ? (customRelay ? `${s.server_id} · ${s.relay}` : s.server_id)
            : formatConnectAddress(s.address, s.port);
          const isJoining = joiningId === s.id;
          return `
            <div class="ws-server-item">
              <div class="ws-server-meta">
                <div class="ws-server-title">
                  <span class="ws-server-name">${esc(s.name)}</span>
                  <span class="chip">${icon(usesRelay ? 'globe' : 'link')}${esc(usesRelay ? t('Relay') : t('Direct'))}</span>
                  ${s.password ? `<span class="chip">${icon('lock')}${esc(t('Password'))}</span>` : ''}
                </div>
                <span class="ws-server-addr">${esc(subtitle)}</span>
              </div>
              <div class="ws-actions">
                <button class="btn primary sm" data-join="${esc(s.id)}" ${busy || isJoining ? 'disabled' : ''}>${icon(isJoining ? 'loader-circle' : 'play', isJoining ? 'spin' : '')}${esc(isJoining ? t('Launching...') : t('Join'))}</button>
                <button class="btn quiet sm" data-copy-srv="${esc(s.id)}" title="${esc(t('Copy server info'))}">${icon('copy')}</button>
                <button class="btn quiet sm" data-edit="${esc(s.id)}" ${busy ? 'disabled' : ''} title="${esc(t('Edit'))}">${icon('pencil')}</button>
                <button class="btn quiet sm" data-remove="${esc(s.id)}" ${busy ? 'disabled' : ''} title="${esc(t('Remove'))}">${icon('trash-2')}</button>
              </div>
            </div>`;
        }).join('')
      : `<div class="empty">
          ${icon('globe')}
          <strong>${esc(t('No saved worlds yet'))}</strong>
          <span>${esc(t('Add a friend\'s world below to join in one click.'))}</span>
        </div>`;

    const isDirect = addForm.mode === 'direct';

    return `
      <div class="ws-section">
        <div class="banner info">
          ${icon('info')}
          <div class="grow">${esc(t('Joining a co-op world uses a separate client profile — your single-player save is never overwritten.'))}</div>
        </div>
        ${group(t('Saved worlds'), [`<div class="ws-server-list">${items}</div>`])}
        ${group(editingId ? t('Edit world') : t('Add a world'), [`
          <div class="ws-add-body">
            <div class="ws-head">
              <span class="dim">${esc(t('Connection type'))}</span>
              ${segmented('ws-add-mode', [
                { value: 'relay', label: t('Relay (Server ID)') },
                { value: 'direct', label: t('Direct connect (IP & Port)') },
              ], isDirect ? 'direct' : 'relay', { label: t('Connection type') })}
            </div>
            <div class="ws-add-grid">
              <label class="form-field">
                <span>${esc(t('World name'))}</span>
                ${field('ws-add-name', addForm.name, t('Friends Island'))}
              </label>
              ${!isDirect ? `
                <label class="form-field">
                  <span>${esc(t('Server ID'))}</span>
                  ${field('ws-add-sid', addForm.server_id, 'my-island', { mono: true })}
                </label>
                <label class="form-field">
                  <span>${esc(t('Password (optional)'))}</span>
                  ${field('ws-add-pass', addForm.password, t('Leave blank if none'))}
                </label>
                <label class="form-field">
                  <span>${esc(t('Custom relay address (optional)'))}</span>
                  ${field('ws-add-relay', addForm.relay, PUBLIC_WORLD_RELAY, { mono: true })}
                </label>
              ` : `
                <label class="form-field">
                  <span>${esc(t('Server address'))}</span>
                  ${field('ws-add-addr', addForm.address, 'example.com', { mono: true })}
                </label>
                <label class="form-field">
                  <span>${esc(t('Port'))}</span>
                  ${field('ws-add-port', addForm.port, String(DEFAULT_PORT), { mono: true })}
                </label>
                <label class="form-field">
                  <span>${esc(t('Password (optional)'))}</span>
                  ${field('ws-add-pass', addForm.password, t('Leave blank if none'))}
                </label>
              `}
            </div>
            ${addError ? `<div class="ws-inline-err" role="alert">${esc(addError)}</div>` : ''}
            <div class="ws-actions">
              <button class="btn primary sm" data-act="add-server">${icon(editingId ? 'check' : 'plus')}${esc(editingId ? t('Save changes') : t('Add world'))}</button>
              ${editingId ? `<button class="btn quiet sm" data-act="cancel-edit">${esc(t('Cancel'))}</button>` : ''}
            </div>
          </div>
        `])}
      </div>`;
  }

  function readHostInputs() {
    const sel = el.querySelector('#ws-world-select');
    if (sel) host.world_dir = sel.value;
    const portEl = el.querySelector('#ws-port');
    if (portEl) {
      const p = parsePort(portEl.value, null);
      host.port = p !== null ? p : portEl.value;
    }
    const passEl = el.querySelector('#ws-password');
    if (passEl) host.password = passEl.value;
    const maxEl = el.querySelector('#ws-max-players');
    if (maxEl) {
      const m = parseMaxPlayers(maxEl.value, null);
      host.max_players = m !== null ? m : maxEl.value;
    }
    const relayEl = el.querySelector('#ws-relay');
    if (relayEl) host.relay = relayEl.value.trim();
    const sidEl = el.querySelector('#ws-server-id');
    if (sidEl) host.server_id = sidEl.value.trim();
  }

  function readAddInputs() {
    const nameEl = el.querySelector('#ws-add-name');
    if (nameEl) addForm.name = nameEl.value;
    const addrEl = el.querySelector('#ws-add-addr');
    if (addrEl) addForm.address = addrEl.value;
    const portEl = el.querySelector('#ws-add-port');
    if (portEl) addForm.port = portEl.value;
    const passEl = el.querySelector('#ws-add-pass');
    if (passEl) addForm.password = passEl.value;
    const relayEl = el.querySelector('#ws-add-relay');
    if (relayEl) addForm.relay = relayEl.value;
    const sidEl = el.querySelector('#ws-add-sid');
    if (sidEl) addForm.server_id = sidEl.value;
  }

  async function doStart(andJoin) {
    readHostInputs();
    const err = validateHostSettings(host);
    if (err) {
      toast(hostErrorText(err), 'error');
      return;
    }
    if (selectedWorldNeedsInit()) {
      toast(t('This fresh world needs one-time setup first. Click Set up fresh world above.'), 'error');
      return;
    }
    stopRequested = false;
    busy = true;
    draw();
    try {
      await persistConfig();
      status = await api.worldServerStart({
        opts: {
          worldDir: host.world_dir,
          port: parsePort(host.port, DEFAULT_PORT) ?? DEFAULT_PORT,
          password: host.password,
          maxPlayers: parseMaxPlayers(host.max_players, MAX_PLAYERS) ?? MAX_PLAYERS,
          mode: host.mode,
          relay: relayOrPublic(host.relay),
          serverId: host.server_id,
        },
      });
      toast(t('World server started'), 'ok');
      if (andJoin) {
        joiningWhenReady = true;
        busy = false;
        draw();
        const deadline = Date.now() + READY_WAIT_MS;
        while (!destroyed && !stopRequested && Date.now() < deadline) {
          const st = await api.worldServerStatus({ tailLines: 120 }).catch(() => null);
          if (destroyed || stopRequested) return;
          if (!st || !st.running) {
            joiningWhenReady = false;
            status = st || status;
            const msg = st?.exitCode && st.exitCode !== 0
              ? t('World server stopped before becoming ready (code {code})', { code: st.exitCode })
              : t('World server stopped before becoming ready');
            toast(msg, 'error');
            draw();
            return;
          }
          const wasReady = status.ready;
          status = st;
          updateLogView(status.logTail);
          if (st.ready || isServerReady(st.logTail)) {
            await api.worldServerJoin({
              address: '127.0.0.1',
              port: st.port || parsePort(host.port, DEFAULT_PORT) || DEFAULT_PORT,
              password: host.password,
              relay: null,
              serverId: null,
            });
            joiningWhenReady = false;
            toast(t('Joining local world server'), 'ok');
            draw();
            return;
          }
          if (wasReady !== status.ready) draw();
          await new Promise((r) => setTimeout(r, POLL_MS));
        }
        joiningWhenReady = false;
        if (!destroyed && !stopRequested) toast(t('Timed out waiting for the world server to become ready'), 'error');
      }
    } catch (e) {
      joiningWhenReady = false;
      toast(errText(e), 'error');
    } finally {
      joiningWhenReady = false;
      busy = false;
      if (!destroyed) draw();
    }
  }

  async function doCreateNew() {
    const nameEl = el.querySelector('#ws-create-name');
    createName = normalizeWorldName(nameEl ? nameEl.value : createName);
    busy = true;
    draw();
    try {
      const created = await api.worldServerCreateNew({ name: createName || 'My World' });
      worlds = await api.worldServerWorlds().catch(() => worlds);
      host.world_dir = created.path;
      createOpen = false;
      createName = '';
      await refreshBackups();
      await persistConfig();
      if (created.has_save) {
        toast(t('Created server world {name}', { name: created.name }), 'ok');
      } else {
        toast(t('Created fresh world {name} — click Set up fresh world to generate the island', { name: created.name }), 'ok');
      }
    } catch (e) {
      toast(errText(e), 'error');
    } finally {
      busy = false;
      if (!destroyed) draw();
    }
  }

  async function doCreate(sourceDirOverride, pickFolder) {
    const nameEl = el.querySelector('#ws-create-name');
    createName = normalizeWorldName(nameEl ? nameEl.value : createName);
    let sourceDir = sourceDirOverride ?? null;
    if (pickFolder) {
      const picked = await api.pickFolder({ title: t('Choose a save folder to copy'), start: createSource || null });
      if (!picked) return;
      createSource = picked;
      sourceDir = picked;
    }
    busy = true;
    draw();
    try {
      const created = await api.worldServerCreateFromSave({ name: createName || 'My World', sourceDir });
      worlds = await api.worldServerWorlds().catch(() => worlds);
      host.world_dir = created.path;
      createOpen = false;
      createName = '';
      await refreshBackups();
      await persistConfig();
      toast(t('Created server world {name}', { name: created.name }), 'ok');
    } catch (e) {
      toast(errText(e), 'error');
    } finally {
      busy = false;
      if (!destroyed) draw();
    }
  }

  function bind() {
    el.querySelectorAll('input[name="ws-tab"]').forEach((r) => {
      r.addEventListener('change', () => {
        if (!r.checked || r.value === tab) return;
        if (tab === 'host') readHostInputs();
        else readAddInputs();
        tab = r.value;
        draw();
      });
    });

    el.querySelectorAll('input[name="ws-host-mode"]').forEach((r) => {
      r.addEventListener('change', async () => {
        if (!r.checked) return;
        readHostInputs();
        host.mode = r.value === 'direct' ? 'direct' : 'relay';
        await persistConfig().catch(() => {});
        draw();
      });
    });

    el.querySelectorAll('input[name="ws-create-mode"]').forEach((r) => {
      r.addEventListener('change', () => {
        if (!r.checked) return;
        const nameEl = el.querySelector('#ws-create-name');
        if (nameEl) createName = nameEl.value;
        createMode = r.value === 'copy' ? 'copy' : 'fresh';
        draw();
      });
    });

    el.querySelectorAll('input[name="ws-add-mode"]').forEach((r) => {
      r.addEventListener('change', () => {
        if (!r.checked) return;
        readAddInputs();
        addForm.mode = r.value === 'direct' ? 'direct' : 'relay';
        addError = '';
        draw();
      });
    });

    const adv = el.querySelector('#ws-adv');
    if (adv) adv.addEventListener('toggle', () => { advOpen = adv.open; });

    const worldSel = el.querySelector('#ws-world-select');
    if (worldSel) {
      worldSel.addEventListener('change', async () => {
        readHostInputs();
        host.world_dir = worldSel.value;
        await refreshBackups();
        await persistConfig().catch(() => {});
        draw();
      });
    }

    // Live-sync Server ID into the Share card as the user types.
    const sidInput = el.querySelector('#ws-server-id');
    if (sidInput) {
      sidInput.addEventListener('input', () => {
        host.server_id = sidInput.value.trim();
        const codeSpan = el.querySelector('.ws-share-code span');
        if (codeSpan) codeSpan.textContent = host.server_id || t('Enter a Server ID below');
      });
      sidInput.addEventListener('change', () => persistConfig().catch(() => {}));
    }

    const sendCmd = async () => {
      const input = el.querySelector('#ws-cmd-input');
      if (!input || !input.value.trim()) return;
      const line = input.value.trim();
      input.value = '';
      try {
        await api.worldServerSend({ command: line });
        setTimeout(refreshStatus, 400);
      } catch (e) {
        toast(errText(e), 'error');
      }
    };

    const cmdInput = el.querySelector('#ws-cmd-input');
    if (cmdInput) {
      cmdInput.addEventListener('keydown', (ev) => {
        if (ev.key === 'Enter') sendCmd();
      });
    }

    el.querySelectorAll('[data-cmd]').forEach((b) => {
      b.addEventListener('click', async () => {
        try {
          await api.worldServerSend({ command: b.dataset.cmd });
          if (b.dataset.cmd === 'backup') {
            toast(t('Backup requested'), 'ok');
            setTimeout(async () => { await refreshBackups(); if (!destroyed) draw(); }, 1500);
          }
          setTimeout(refreshStatus, 400);
        } catch (e) {
          toast(errText(e), 'error');
        }
      });
    });

    el.querySelectorAll('[data-act]').forEach((b) => {
      b.addEventListener('click', async () => {
        const act = b.dataset.act;
        if (act === 'start') return doStart(false);
        if (act === 'start-join') return doStart(true);
        if (act === 'init-world') {
          if (!host.world_dir) return;
          busy = true;
          draw();
          try {
            await api.worldServerInitWorld({ worldDir: host.world_dir });
            toast(t('Game launched to initialize fresh world. Close the game once you reach the island, then start the server.'), 'ok');
          } catch (e) {
            toast(errText(e), 'error');
          } finally {
            busy = false;
            if (!destroyed) draw();
          }
          return;
        }
        if (act === 'stop') {
          stopRequested = true;
          joiningWhenReady = false;
          busy = true;
          draw();
          try {
            status = await api.worldServerStop();
            await refreshBackups();
            toast(t('World server stopped'), 'ok');
          } catch (e) {
            toast(errText(e), 'error');
          } finally {
            busy = false;
            if (!destroyed) draw();
          }
          return;
        }
        if (act === 'join-local') {
          busy = true;
          draw();
          try {
            await api.worldServerJoin({
              address: '127.0.0.1',
              port: status.port || parsePort(host.port, DEFAULT_PORT) || DEFAULT_PORT,
              password: host.password,
              relay: null,
              serverId: null,
            });
            toast(t('Joining local world server'), 'ok');
          } catch (e) {
            toast(errText(e), 'error');
          } finally {
            busy = false;
            if (!destroyed) draw();
          }
          return;
        }
        if (act === 'copy-sid') {
          readHostInputs();
          return copyWithFeedback(b, host.server_id, t('Server ID copied'));
        }
        if (act === 'copy-share') {
          readHostInputs();
          const lines = host.mode === 'direct'
            ? [`Port: ${host.port}`, ...(host.password ? [`Password: ${host.password}`] : [])]
            : [
                `Server ID: ${host.server_id}`,
                ...(host.relay && host.relay !== PUBLIC_WORLD_RELAY ? [`Relay: ${host.relay}`] : []),
                ...(host.password ? [`Password: ${host.password}`] : []),
              ];
          return copyWithFeedback(b, lines.join('\n'), t('Connection details copied'));
        }
        if (act === 'regen-sid') {
          readHostInputs();
          host.server_id = newServerId();
          await persistConfig().catch(() => {});
          draw();
          return;
        }
        if (act === 'copy-log') {
          const text = status.logTail.length ? status.logTail.join('\n') : '';
          if (!text) return toast(t('No log output yet.'), 'error');
          return copyWithFeedback(b, text, t('Server log copied'));
        }
        if (act === 'open-world') {
          try {
            await api.worldServerOpenDir({ path: host.world_dir || null });
          } catch (e) {
            toast(errText(e), 'error');
          }
          return;
        }
        if (act === 'open-backups') {
          if (!host.world_dir) return;
          try {
            const sep = host.world_dir.includes('\\') ? '\\' : '/';
            await api.worldServerOpenDir({ path: `${host.world_dir}${sep}world-server${sep}backups` });
          } catch (e) {
            toast(errText(e), 'error');
          }
          return;
        }
        if (act === 'backup-now') {
          if (!host.world_dir) return;
          if (status.running) {
            try {
              await api.worldServerSend({ command: 'backup' });
              toast(t('Backup requested from running server'), 'ok');
              setTimeout(async () => { await refreshBackups(); if (!destroyed) draw(); }, 1500);
            } catch (e) {
              toast(errText(e), 'error');
            }
            return;
          }
          backingUp = true;
          draw();
          try {
            await api.worldServerBackupNow({ worldDir: host.world_dir });
            await refreshBackups();
            toast(t('World backup created'), 'ok');
          } catch (e) {
            toast(errText(e), 'error');
          } finally {
            backingUp = false;
            if (!destroyed) draw();
          }
          return;
        }
        if (act === 'pick-world') {
          const picked = await api.pickFolder({ title: t('Choose a world folder'), start: host.world_dir || null });
          if (picked) {
            readHostInputs();
            host.world_dir = picked;
            createOpen = false;
            await refreshBackups();
            await persistConfig().catch(() => {});
            draw();
          }
          return;
        }
        if (act === 'open-create') { readHostInputs(); createOpen = true; draw(); el.querySelector('#ws-create-name')?.focus(); return; }
        if (act === 'close-create') { createOpen = false; draw(); return; }
        if (act === 'create-from-current') return doCreate(null, false);
        if (act === 'create-from-pick') return doCreate(null, true);
        if (act === 'create-new') return doCreateNew();
        if (act === 'send-cmd') return sendCmd();
        if (act === 'cancel-edit') {
          editingId = null;
          addError = '';
          addForm = { mode: 'relay', name: '', address: '', port: String(DEFAULT_PORT), password: '', relay: '', server_id: '' };
          draw();
          return;
        }
        if (act === 'add-server') {
          readAddInputs();
          const candidate = addForm.mode === 'direct'
            ? {
                mode: 'direct',
                name: addForm.name,
                address: addForm.address,
                port: addForm.port,
                password: addForm.password,
                relay: '',
                server_id: '',
              }
            : {
                mode: 'relay',
                name: addForm.name,
                address: '',
                port: DEFAULT_PORT,
                password: addForm.password,
                relay: addForm.relay,
                server_id: addForm.server_id,
              };
          const err = validateServerEntry(candidate);
          if (err) {
            addError = entryErrorText(err);
            draw();
            return;
          }
          addError = '';
          const entry = {
            id: editingId || `srv-${Date.now()}-${Math.floor(Math.random() * 10000)}`,
            name: candidate.name.trim(),
            address: candidate.address.trim(),
            port: parsePort(candidate.port, DEFAULT_PORT) ?? DEFAULT_PORT,
            password: candidate.password,
            relay: candidate.relay.trim(),
            server_id: candidate.server_id.trim(),
          };
          if (editingId) {
            servers = servers.map((s) => (s.id === editingId ? entry : s));
            editingId = null;
            toast(t('World updated'), 'ok');
          } else {
            servers.push(entry);
            toast(t('World added'), 'ok');
          }
          addForm = { mode: 'relay', name: '', address: '', port: String(DEFAULT_PORT), password: '', relay: '', server_id: '' };
          await persistConfig().catch((e) => toast(errText(e), 'error'));
          draw();
        }
      });
    });

    el.querySelectorAll('[data-join]').forEach((b) => {
      b.addEventListener('click', async () => {
        const entry = servers.find((s) => s.id === b.dataset.join);
        if (!entry) return;
        joiningId = entry.id;
        draw();
        try {
          const usesRelay = entryUsesRelay(entry);
          await api.worldServerJoin({
            address: usesRelay ? '' : (entry.address || ''),
            port: entry.port || DEFAULT_PORT,
            password: entry.password || '',
            relay: usesRelay ? relayOrPublic(entry.relay) : null,
            serverId: usesRelay ? (entry.server_id || null) : null,
          });
          toast(t('Joining {name}', { name: entry.name }), 'ok');
        } catch (e) {
          toast(errText(e), 'error');
        } finally {
          joiningId = null;
          if (!destroyed) draw();
        }
      });
    });

    el.querySelectorAll('[data-copy-srv]').forEach((b) => {
      b.addEventListener('click', async () => {
        const entry = servers.find((s) => s.id === b.dataset.copySrv);
        if (!entry) return;
        const text = entryUsesRelay(entry)
          ? entry.server_id
          : formatConnectAddress(entry.address, entry.port);
        await copyWithFeedback(b, text, t('Server info copied'));
      });
    });

    el.querySelectorAll('[data-edit]').forEach((b) => {
      b.addEventListener('click', () => {
        const entry = servers.find((s) => s.id === b.dataset.edit);
        if (!entry) return;
        editingId = entry.id;
        addError = '';
        addForm = {
          mode: entryUsesRelay(entry) ? 'relay' : 'direct',
          name: entry.name || '',
          address: entry.address || '',
          port: String(entry.port || DEFAULT_PORT),
          password: entry.password || '',
          relay: entry.relay || '',
          server_id: entry.server_id || '',
        };
        draw();
        el.querySelector('#ws-add-name')?.focus();
      });
    });

    el.querySelectorAll('[data-remove]').forEach((b) => {
      b.addEventListener('click', async () => {
        const id = b.dataset.remove;
        if (editingId === id) editingId = null;
        servers = servers.filter((s) => s.id !== id);
        await persistConfig().catch((e) => toast(errText(e), 'error'));
        draw();
      });
    });
  }

  function draw() {
    el.innerHTML = `
      <div class="page worldserver">
        <div class="ws-head">
          <div class="ws-title-wrap">
            <h1>${esc(t('Co-op'))}</h1>
            <p class="ws-subtitle">${esc(t('Host a shared persistent world on this PC, or join a friend\'s world.'))}</p>
          </div>
          ${segmented('ws-tab', [
            { value: 'host', label: t('Host a world') },
            { value: 'join', label: t('Join a world') },
          ], tab, { label: t('Co-op') })}
        </div>
        ${tab === 'host' ? hostHtml() : joinHtml()}
      </div>`;
    bind();
    const logEl = el.querySelector('#ws-log');
    if (logEl) logEl.scrollTop = logEl.scrollHeight;
  }

  draw();
  return dispose;
}
