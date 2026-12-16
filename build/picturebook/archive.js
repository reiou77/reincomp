// The editor works from file://. Write ordinary stored ZIPs without a service,
// and read both those and the deflated ZIPs made by build/mod_pack.py.
const archive = (() => {
  const encode = new TextEncoder()
  const decode = new TextDecoder("utf-8", {fatal: true})
  const limit = 96 * 1024 * 1024
  const table = Uint32Array.from({length: 256}, (_, n) => {
    for (let i = 0; i < 8; i++) n = (n >>> 1) ^ ((n & 1) ? 0xedb88320 : 0)
    return n
  })
  function crc(bytes) {
    let result = 0xffffffff
    for (const b of bytes) result = (result >>> 8) ^ table[(result ^ b) & 255]
    return (result ^ 0xffffffff) >>> 0
  }
  function check(ok, message = "The ZIP is incomplete or damaged.") {
    if (!ok) throw new Error(message)
  }
  function build(entries) {
    const local = [], directory = []
    let pos = 0, length = 0
    for (const [name, bytes] of entries) {
      const key = encode.encode(name)
      const header = new DataView(new ArrayBuffer(46))
      const u16 = (i,n) => header.setUint16(i,n,true)
      const u32 = (i,n) => header.setUint32(i,n,true)
      u32(0, 0x02014b50)
      u16(4, 20)
      u16(6, 20)
      u16(8, 0x800)
      u16(14, 33) // 1980-01-01
      u32(16, crc(bytes))
      u32(20, bytes.length)
      u32(24, bytes.length)
      u16(28, key.length)
      u32(42, pos)
      const file = new DataView(header.buffer.slice(0,30))
      file.setUint32(0, 0x04034b50, true)
      new Uint8Array(file.buffer,4).set(new Uint8Array(header.buffer,6,26))
      local.push(file, key, bytes)
      directory.push(header, key)
      pos += 30 + key.length + bytes.length
      length += 46 + key.length
    }
    check(entries.size <= 512 && pos + length + 22 <= limit, "Use less than 96 MiB of artwork and audio in the editor.")
    const end = new DataView(new ArrayBuffer(22))
    end.setUint32(0, 0x06054b50, true)
    end.setUint16(8, entries.size, true)
    end.setUint16(10, entries.size, true)
    end.setUint32(12, length, true)
    end.setUint32(16, pos, true)
    return new Blob([...local, ...directory, end], {type:"application/zip"})
  }
  async function extract(blob) {
    check(blob.size <= limit, "Choose a picturebook ZIP under 96 MiB.")
    const data = new Uint8Array(await blob.arrayBuffer())
    const meta = new DataView(data.buffer)
    const u16 = i => meta.getUint16(i, true)
    const u32 = i => meta.getUint32(i, true)
    let end = data.length - 22
    while (end >= 0 && u32(end) !== 0x06054b50 && end >= data.length - 65557) end--
    check(end >= 0 && u32(end) === 0x06054b50 && u16(end+20) === data.length - end - 22)
    const count = u16(end+10), entries = new Map(), names = new Set()
    let pos = u32(end+16), total = 0
    check(count > 0 && count <= 512 && pos + u32(end+12) === end)
    for (let i = 0; i < count; i++) {
      check(pos + 46 <= end && u32(pos) === 0x02014b50)
      const method = u16(pos+10), sum = u32(pos+16), packed = u32(pos+20), size = u32(pos+24)
      const n = u16(pos+28), start = u32(pos+42)
      const name = decode.decode(data.subarray(pos+46, pos+46+n))
      check((name === "mod.json" || /^[a-z0-9_-][a-z0-9_.-]{0,119}\.(png|jpe?g|wav|mp3|ogg)$/i.test(name))
        && !names.has(name.toLowerCase()), "Open a single picturebook ZIP with mod.json and its media at the top level.")
      names.add(name.toLowerCase())
      check(!(u16(pos+8)&1) && [0,8].includes(method), "Use an unencrypted ZIP with stored or deflated files.")
      check(start + 30 <= pos && u32(start) === 0x04034b50 && u16(start+8) === method)
      total += size
      check(total <= limit && (name !== "mod.json" || size <= 1048576), "That pack is too large to edit here.")
      const offset = start + 30 + u16(start+26) + u16(start+28)
      check(offset + packed <= pos)
      const raw = data.subarray(offset, offset+packed)
      let bytes = raw
      if (method === 8) {
        const stream = new Blob([raw]).stream().pipeThrough(new DecompressionStream("deflate-raw"))
        bytes = new Uint8Array(size)
        let at = 0
        const reader = stream.getReader()
        while (true) {
          const {done, value} = await reader.read()
          if (done) break
          if (at + value.length > size) {
            await reader.cancel()
            throw new Error("An archive entry exceeds its stated size.")
          }
          bytes.set(value, at)
          at += value.length
        }
        check(at === size)
      }
      check(bytes.length === size && crc(bytes) === sum)
      entries.set(name, bytes)
      pos += 46 + n + u16(pos+30) + u16(pos+32)
    }
    check(pos === end && entries.has("mod.json"))
    return entries
  }
  return {build, extract, encode: text => encode.encode(text), decode: bytes => decode.decode(bytes)}
})()
