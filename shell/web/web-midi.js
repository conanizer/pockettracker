// Port selection stays in the tracker's MIDI screen. Keep the actual port object
// during rescans: a newly plugged device can change the enumeration order.
function createWebMidi(button, status, canvas) {
  let access;
  const active = [null, null];
  const failed = new Set();
  const queue = new Uint8Array(4096);
  let used = 0;

  function ports(side) {
    if (!access) return [];
    const devices = side ? access.outputs : access.inputs;
    return Array.from(devices.values()).filter(p => p.state === 'connected' && !failed.has(p));
  }
  function name(side, index) {
    const devices = ports(side);
    const label = p => p.name?.trim() || p.manufacturer?.trim() || 'MIDI';
    const port = devices[index];
    if (!port) return '';
    const text = label(port);
    const matches = devices.filter(p => label(p) === text);
    return matches.length > 1 ? `${text} ${matches.indexOf(port)+1}` :
      ['OFF','AUTO'].includes(text) ? `MIDI ${text}` : text;
  }
  function connected(side) {
    const port = active[side];
    return port?.state === 'connected' && !failed.has(port);
  }
  function report() {
    if (!access) return;
    const labels = ['In','Out'].map((label, side) => {
      const devices = ports(side);
      const index = devices.indexOf(active[side]);
      return `${label}: ${index < 0 ? `${devices.length} available` : name(side,index)}`;
    });
    status.textContent = labels.join(' · ') + (failed.size ? ' · Port error. Retry MIDI.' : '');
    button.textContent = failed.size ? 'Retry MIDI' : 'Disable MIDI';
  }
  function disconnect(side) {
    const port = active[side];
    active[side] = null;
    if (!side) used = 0;
    if (port) {
      if (!side) port.onmidimessage = null;
      port.close().catch(() => {});
    }
    report();
  }
  function reject(side, port) {
    if (port !== active[side]) return;
    failed.add(port);
    disconnect(side);
  }
  function connect(side, index) {
    const port = ports(side)[index];
    if (!port) return false;
    active[side] = port;
    try {
      port.open().catch(() => reject(side, port));
      if (!side) port.onmidimessage = ({data}) => {
        if (active[0] !== port || !data.length || data[0] === 0xf0) return;
        if (used + data.length > queue.length) {
          // Lost note-offs could leave the engine playing indefinitely.
          used = 0;
          for (let ch=0; ch<16; ++ch) {
            queue.set([0xb0+ch,123,0], used);
            used += 3;
          }
        }
        if (data.length <= queue.length-used) {
          queue.set(data, used);
          used += data.length;
        }
      };
      report();
      return true;
    } catch {
      reject(side, port);
      return false;
    }
  }
  function send(bytes) {
    if (!connected(1)) return false;
    try { active[1].send(bytes); return true; }
    catch { reject(1, active[1]); return false; }
  }
  function panic() {
    if (connected(1)) {
      for (let ch=0; ch<16; ++ch) send([0xb0+ch,123,0]);
    }
  }
  window.addEventListener('pagehide', panic);
  button.disabled = !navigator.requestMIDIAccess;
  if (button.disabled) status.textContent = 'Web MIDI unavailable. Try Chrome or Edge on HTTPS or localhost.';
  button.onclick = async () => {
    canvas.focus();
    if (access && failed.size) {
      failed.clear();
      report();
      return;
    }
    if (access) {
      access.onstatechange = null;
      panic();
      disconnect(0);
      disconnect(1);
      access = null;
      button.textContent = 'Enable MIDI';
      status.textContent = 'MIDI off';
      return;
    }
    button.disabled = true;
    status.textContent = 'Waiting for permission…';
    try {
      access = await navigator.requestMIDIAccess({sysex:false});
      access.onstatechange = ({port}) => {
        if (port.state === 'disconnected') {
          failed.delete(port);
          const side = active.indexOf(port);
          if (side >= 0) disconnect(side);
        }
        report();
      };
      report();
    } catch (error) {
      status.textContent = `MIDI unavailable (${error.name}). Check site permissions.`;
    } finally {
      button.disabled = false;
    }
  };
  return {ports, name, connected, connect, disconnect, send, read(dest) {
    const n = used;
    if (n) dest.set(queue.subarray(0,n));
    used = 0;
    return n;
  }};
}
