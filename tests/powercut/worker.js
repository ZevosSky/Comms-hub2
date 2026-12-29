// A file of the page's own, with a handle that writes at once, as web apps with SQLite have it: 1000 bytes for each number, then a flush.
const text = n => new TextEncoder().encode((n + '|').repeat(1000).slice(0, 1000));
let handle = null, probes = null;
onmessage = async e =>
{
    try
    {
        if (!handle)
        {
            const root = await navigator.storage.getDirectory();
            handle = await (await root.getFileHandle('own', { create: true })).createSyncAccessHandle();
            probes = await (await root.getFileHandle('probe', { create: true })).createSyncAccessHandle();
        }
        const read = (from, at, bytes) => { const b = new Uint8Array(bytes); return b.subarray(0, from.read(b, { at })); };
        if (e.data.look)
        {
            const size = handle.getSize(), wrong = [], holes = [];
            const probe = new TextDecoder().decode(read(probes, 0, 100));
            let n = 0;
            for (let i = 1; i * 1000 <= size; ++i)
            {
                const is = read(handle, (i - 1) * 1000, 1000), be = text(i);
                if (is.every((b, at) => b == be[at])) { n = i; }
                else if (is.some(b => b)) { wrong.push(i); }
                else { holes.push(i); }
            }
            postMessage({ n, size, probe, wrong: wrong.slice(0, 20), wrongs: wrong.length, holes: holes.filter(i => i < n) });
            return;
        }
        const to = e.data.probe ? probes : handle;
        if (e.data.probe) { to.truncate(0); }
        to.write(e.data.probe ? new TextEncoder().encode(e.data.probe) : text(e.data.n), { at: e.data.probe ? 0 : (e.data.n - 1) * 1000 });
        to.flush();
        postMessage('');
    }
    catch (error) { postMessage({ n: -1, error: String(error) }); }
};
