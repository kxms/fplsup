// Reuse verified DEFLATE streams and generate the checksum file on demand.
(() => {
  const pending = new Map();
  async function verify(bytes, expected) {
    const hash = new Uint8Array(await crypto.subtle.digest("SHA-256", bytes));
    if (Array.from(hash, b => b.toString(16).padStart(2, "0")).join("") !== expected)
      throw new Error("SHA-256 mismatch");
    return bytes;
  }

  function part(sha) {
    if (!pending.has(sha)) {
      const request = fetch("parts/" + sha + ".deflate", {cache: "no-cache", signal: AbortSignal.timeout(45000)})
        .then(response => {
          if (!response.ok) throw new Error("HTTP " + response.status);
          return response.arrayBuffer();
        })
        .then(data => verify(data, sha))
        .catch(error => { pending.delete(sha); throw error; });
      pending.set(sha, request);
    }
    return pending.get(sha);
  }

  window.assembleCard = async pkg => {
    const members = pkg.entries.map(([id, stamp]) => {
      const [name, sha, crc, size, rawHash] = window.FPL_FILES[id];
      return {name, sha, crc, size, rawHash, stamp, method: 8};
    });
    const streams = await Promise.all(members.map(m => part(m.sha)));
    const files = Object.fromEntries(members.map(m => [m.name, m.rawHash]));
    const manifest = {model: "SIGMA fp L", firmware: "3.02", files};
    const checksum = new TextEncoder().encode(JSON.stringify(manifest, null, 2) + "\n");
    let crc = -1;
    for (const byte of checksum) {
      crc ^= byte;
      for (let bit = 0; bit < 8; bit++) crc = (crc >>> 1) ^ (crc & 1 ? 0xedb88320 : 0);
    }
    members.push({name: "SHA256.json", crc: ~crc, size: checksum.length, stamp: 0x00210000, method: 0});
    streams.push(checksum);
    const bytes = new Uint8Array(pkg.bytes);
    const view = new DataView(bytes.buffer);
    let pos = 0;
    function word(n) { view.setUint16(pos, n, true); pos += 2; }
    function long(n) { view.setUint32(pos, n, true); pos += 4; }
    function append(data) { bytes.set(data, pos); pos += data.length; }
    const offsets = [];
    function headers(central) {
      members.forEach(({name, stamp, crc, size, method}, i) => {
        if (central) {
          long(0x02014b50); word(0x0314); // Unix, ZIP 2.0
        } else {
          offsets.push(pos);
          long(0x04034b50);
        }
        word(20); word(0); word(method); long(stamp); long(crc);
        long(streams[i].byteLength); long(size); word(name.length); word(0);
        if (central) {
          word(0); word(0); word(0); long(0o600 << 16); long(offsets[i]);
        }
        append(new TextEncoder().encode(name));
        if (!central) append(new Uint8Array(streams[i]));
      });
    }
    headers(false);
    const start = pos;
    headers(true);
    const length = pos - start;
    long(0x06054b50); word(0); word(0); word(offsets.length); word(offsets.length);
    long(length); long(start); word(0);
    if (pos !== bytes.length) throw new Error("ZIP size mismatch");
    return new Blob([await verify(bytes, pkg.sha256)], {type: "application/zip"});
  };
})();
