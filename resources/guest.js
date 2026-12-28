/**
 * @file guest.js
 * @brief Runs first in every frame of every page, in both engines. Remembers which editors the user wrote in and which
 *        camera, microphone and screen tracks and which calls are live, so the memory saver never drops unsent text, a
 *        call, a stream someone is watching or a file on its way. Also says whether a film is running: such a page is
 *        never slowed.
 *
 * It also holds back sign-in dialogs (passkey, security key, "Sign in with ...") that a page opens before anyone has
 * touched it. That is a courtesy, not a protection: a page that wants to can still reach the browser's own function, for
 * example through a new empty frame.
 *
 * Apart from that it only observes. Nothing is sent anywhere: the native side PULLS an answer by calling
 * window.__commsHubState(askUnload), which returns the string
 *     {"draft":boolean,"captures":number,"watching":boolean,"sending":boolean,"veto":boolean}
 * The page can lie or break it. That is accepted: the answer is untrusted, and all it can do is delay sleeping and keep the
 * page at full speed.
 */
(() => {
    "use strict";

    // A frame's first about:blank and the page that replaces it can share one window. The first run is still alive
    // then, but its listeners went with the old document: asking it once puts them back.
    if (Object.prototype.hasOwnProperty.call(window, "__commsHubState")) {
        try { window.__commsHubState(false); } catch {}
        return;
    }

    // Kept before any page script runs. Pages patch these (zone.js wraps addEventListener), and adding a listener twice
    // is only harmless while it is the browser's own function that gets the same callback.
    const { apply } = Reflect;
    const { addEventListener, dispatchEvent } = EventTarget.prototype;
    const { createEvent } = Document.prototype;
    const { then } = Promise.prototype;
    const WeakReference = WeakRef;
    const listen = (target, type, listener) => apply(addEventListener, target, [type, listener, true]);

    // A set of weak references that forgets what was collected or is no longer wanted each time it is used.
    const weakList = (isWanted) => {
        const known = new WeakSet();
        const references = new Set();
        const live = () => {
            const found = [];
            for (const reference of references) {
                const item = reference.deref();
                if (item && isWanted(item)) { found.push(item); }
                else {
                    references.delete(reference);
                    if (item) { known.delete(item); }
                }
            }
            return found;
        };
        return {
            has: (item) => known.has(item),
            live,
            add(item) {
                if (known.has(item)) { return; }
                live();
                known.add(item);
                references.add(new WeakReference(item));
            }
        };
    };

    // --- Drafts -----------------------------------------------------------------------------------------------------
    // Only text editors count; a search box never holds a draft worth keeping. Editors can live in a child frame, which
    // is another realm, so elements are recognised by nodeType and localName rather than instanceof.
    const textInputTypes = new Set(["text", "email", "url", "tel", "password", "number"]);
    const searchLabel = /^\s*(?:search|find|filter)\b/i;
    const isElement = (node) => node?.nodeType === 1;
    const isTextField = (node) => node.localName === "textarea" || node.localName === "input";

    const editorFor = (event) => {
        for (const node of event.composedPath()) {
            if (!isElement(node)) { continue; }
            if (node.localName === "textarea") { return node.disabled || node.readOnly ? null : node; }
            if (node.localName === "input") {
                return !node.disabled && !node.readOnly && textInputTypes.has(node.type) ? node : null;
            }
            if (node.isContentEditable) {
                let host = node;
                while (host.parentElement?.isContentEditable) { host = host.parentElement; }
                return host;
            }
        }
        return null;
    };
    const isSearch = (element) =>
        element.getAttribute("role") === "searchbox" ||
        Boolean(element.closest("[role='search']")) ||
        searchLabel.test(element.getAttribute("aria-label") ?? "") ||
        searchLabel.test(element.getAttribute("placeholder") ?? "");
    const hasContent = (element) => {
        // The editor of a frame that was taken away, as after sending, stays in its own document, but nobody can get back to it.
        if (!element.isConnected || !element.ownerDocument.defaultView) { return false; }
        const text = isTextField(element) ? element.value : element.textContent;
        // Empty rich-text editors keep zero-width characters to hold the caret.
        return String(text ?? "").replace(/[\u200B-\u200D\u2060\uFEFF]/g, "").trim() !== "";
    };

    // An editor stays listed while it is empty or detached: the next message may be typed into the same one.
    const edited = weakList(() => true);
    const onEdit = (event) => {
        try {
            if (!event.isTrusted) { return; }
            const editor = editorFor(event);
            if (editor && !isSearch(editor)) { edited.add(editor); }
        } catch {}
    };
    const onKey = (event) => {
        try {
            const isShortcut = (event.ctrlKey || event.metaKey) && !event.altKey; // AltGr, which writes, is Ctrl and Alt in one.
            if (event.key.length === 1 && !isShortcut) { onEdit(event); }
        } catch {}
    };
    // "input" is the browser's word that it has changed the text. Many mail editors stop it before that and write by
    // themselves, so what the user does counts as well. Whether there is any text is looked at when the page is asked.
    const watchEditors = (view) => {
        for (const type of ["beforeinput", "input", "change", "paste", "drop"]) { listen(view, type, onEdit); }
        listen(view, "keydown", onKey);
    };

    // --- Same-origin child frames -----------------------------------------------------------------------------------
    // Rich-text editors often live in an iframe without a src that a script fills itself. This file may not run in
    // there, and the frame's input events never reach this window, so its window is watched from here. Being watched
    // twice (by this file inside the frame, or by an ancestor's) is harmless: the answers are combined with "or".
    // A frame only ever watches frames below it. The other way round a removed frame would stay in memory for as long
    // as the frame it watched.
    const maxFrameDepth = 10;
    const maxFramesPerDocument = 50;
    const watchFrame = (element, depth) => {
        if (depth > maxFrameDepth || !isElement(element)) { return; }
        if (element.localName !== "iframe" && element.localName !== "frame") { return; }
        const inner = element.contentDocument; // Null for another origin.
        const view = inner?.defaultView;
        if (!view) { return; }
        // Repeated on purpose: document.open() removes the listeners, and adding a present one does nothing.
        for (const type of ["input", "drop", "paste"]) { listen(view, type, onFile); }
        watchEditors(view);
        listen(view, "blur", onFocusMoved);
        listen(inner, "load", onFrameLoaded);
        let left = maxFramesPerDocument;
        for (const nested of inner.querySelectorAll("iframe, frame")) {
            if (left-- <= 0) { break; }
            watchFrame(nested, depth + 1);
        }
    };
    // An iframe's load event reaches the document (not the window) that holds it, also when it has no src.
    function onFrameLoaded(event) {
        try { watchFrame(event.target, 0); } catch {}
    }
    // Frames inside a shadow tree keep their load event to themselves. Focus moving into one blurs the window it left,
    // and the frame is then the active element.
    function onFocusMoved() {
        try {
            let active = document.activeElement;
            while (active?.shadowRoot?.activeElement) { active = active.shadowRoot.activeElement; }
            watchFrame(active, 0);
        } catch {}
    }

    const attach = () => {
        for (const type of ["input", "drop", "paste"]) { listen(window, type, onFile); }
        watchEditors(window);
        listen(window, "blur", onFocusMoved);
        listen(document, "load", onFrameLoaded);
        rewritten.observe(document, { childList: true });
    };
    // document.open() and document.write() after loading remove every listener of the window without starting a new
    // document. They also replace <html>, and an observer of the document's own children survives to see that.
    const rewritten = new MutationObserver(() => { try { attach(); } catch {} });

    // --- Live capture ----------------------------------------------------------------------------------------------
    const tracks = weakList((track) => track.readyState === "live");
    const watchStream = (stream) => {
        try { for (const track of stream.getTracks()) { tracks.add(track); } } catch {}
        return stream;
    };
    // Replaces a method with one that calls it unchanged and then looks at the result.
    const observe = (prototype, name, after) => {
        const original = prototype?.[name];
        if (typeof original !== "function") { return; }
        // A method, like the original: right name, and `new` refuses it.
        const observed = { [name]() { return after(this, apply(original, this, arguments)); } }[name];
        try { Object.defineProperty(observed, "length", { value: original.length, configurable: true }); } catch {}
        try { prototype[name] = observed; } catch {}
    };
    const watchPromise = (_, promise) => {
        // A side branch: the page gets the very promise the browser made. The empty handler only keeps this branch from
        // reporting an "unhandled rejection" that the page has in fact handled.
        try { apply(then, promise, [watchStream, () => {}]); } catch {}
        return promise;
    };
    observe(window.MediaDevices?.prototype, "getUserMedia", watchPromise);
    observe(window.MediaDevices?.prototype, "getDisplayMedia", watchPromise);
    observe(window.MediaStreamTrack?.prototype, "clone", (track, copy) => {
        if (tracks.has(track)) { tracks.add(copy); }
        return copy;
    });
    observe(window.MediaStream?.prototype, "clone", (stream, copy) => {
        try { if (stream.getTracks().some((track) => tracks.has(track))) { watchStream(copy); } } catch {}
        return copy;
    });
    for (const name of ["getUserMedia", "webkitGetUserMedia"]) {
        const legacy = window.Navigator?.prototype?.[name];
        if (typeof legacy !== "function") { continue; }
        const observed = { [name](constraints, onSuccess, onError) {
            const succeeded = typeof onSuccess !== "function" ? onSuccess
                : (stream) => apply(onSuccess, undefined, [watchStream(stream)]);
            return apply(legacy, this, [constraints, succeeded, onError]);
        } }[name];
        try { window.Navigator.prototype[name] = observed; } catch {}
    }

    // --- Files -----------------------------------------------------------------------------------------------------
    // A page that goes takes its uploads with it. Nobody can see from here when one is over, so a page that was given a file
    // counts as sending it for an hour.
    const sendingFor = 60 * 60 * 1000;
    const now = performance.now.bind(performance);
    let givenAt = -Infinity;
    const onFile = (event) => {
        try {
            const giver = event.dataTransfer ?? event.clipboardData ?? event.composedPath()[0];
            if (event.isTrusted && giver?.files?.length > 0) { givenAt = now(); }
        } catch {}
    };
    // Many pages open the file dialog of a field that is not in the document. Its events do not reach the window.
    const awaitFile = (element, result) => {
        try { if (element.type === "file") { listen(element, "input", onFile); } } catch {}
        return result;
    };
    observe(window.HTMLElement?.prototype, "click", awaitFile);
    observe(window.HTMLInputElement?.prototype, "showPicker", awaitFile);

    // --- Calls and streams -----------------------------------------------------------------------------------------
    // Who only listens in or watches a stream captures nothing, and a silent stream is not heard either.
    const connections = weakList((connection) => connection.signalingState !== "closed");
    observe(window.RTCPeerConnection?.prototype, "setRemoteDescription", (connection, promise) => {
        try { connections.add(connection); } catch {}
        return promise;
    });
    const carriesMedia = (connection) =>
        ["connecting", "connected", "disconnected"].includes(connection.connectionState) && // Not "new" and not "failed".
        connection.getTransceivers().some(({ currentDirection }) =>
            ["sendrecv", "sendonly", "recvonly"].includes(currentDirection)); // Else it only moves data.
    // Some meetings send their pictures that way and paint them. Chat apps keep such a connection open all day, so it only
    // brings full speed and keeps no app awake.
    const carriesData = (connection) => connection.connectionState === "connected" && connection.sctp?.state === "connected";

    // --- Films -----------------------------------------------------------------------------------------------------
    // The engine knows what is heard, but not of a film without sound. A clip that is muted and starts over for ever is
    // decoration. Players also live in shadow trees, which only a look at every element finds, and in closed ones or outside
    // the document, painted on a canvas: those are known from the page's call to play().
    const played = weakList(() => true);
    observe(window.HTMLMediaElement?.prototype, "play", (media, promise) => {
        try { if (media.localName === "video") { played.add(media); } } catch {}
        return promise;
    });
    const isWatched = (video) => !video.paused && !video.ended && !(video.loop && (video.muted || video.volume === 0));
    const showsFilm = (tree) => {
        for (const element of tree.querySelectorAll("*")) {
            if (element.localName === "video" ? isWatched(element) : element.shadowRoot && showsFilm(element.shadowRoot)) { return true; }
        }
        return false;
    };

    // --- The answer ------------------------------------------------------------------------------------------------
    const vetoesUnload = () => {
        // Only a real BeforeUnloadEvent makes the browser honour what an onbeforeunload handler returns.
        const event = apply(createEvent, document, ["BeforeUnloadEvent"]);
        event.initEvent("beforeunload", false, true);
        apply(dispatchEvent, window, [event]);
        return event.defaultPrevented || (typeof event.returnValue === "string" && event.returnValue !== "");
    };
    const ask = (question) => { try { return question(); } catch { return false; } };

    // --- Sign-in prompts -------------------------------------------------------------------------------------------
    // The one place where the page is changed. A signed-out page likes to open the passkey, security key or "Sign in
    // with ..." dialog as soon as it loads, over whatever the user is doing in another app. Such a request is refused
    // the way a dismissed dialog is, unless the page is in front and the user has clicked or typed in it. Every sign-in
    // page has a button to ask again, and that click counts. Autofill suggestions ("conditional") open no dialog.
    const refusalDelay = 500; // Some pages ask again at once: without a pause they would spin.
    const invited = () => document.visibilityState === "visible" && navigator.userActivation?.hasBeenActive !== false;
    const opensDialog = (options) =>
        Boolean(options) && options.mediation !== "conditional" && Boolean(options.publicKey || options.identity);
    for (const name of ["get", "create"]) {
        const prototype = window.CredentialsContainer?.prototype;
        const original = prototype?.[name];
        if (typeof original !== "function") { continue; }
        const asked = { [name](options) {
            if (!ask(() => opensDialog(options)) || ask(invited)) { return apply(original, this, arguments); }
            return new Promise((_, reject) => setTimeout(() => {
                const signal = options.signal;
                reject(signal?.aborted ? signal.reason : new DOMException("The operation was not allowed.", "NotAllowedError"));
            }, refusalDelay));
        } }[name];
        try { Object.defineProperty(asked, "length", { value: original.length, configurable: true }); } catch {}
        try { prototype[name] = asked; } catch {}
    }

    const state = (askUnload) => {
        ask(attach);
        const draft = ask(() => edited.live().some((editor) => ask(() => hasContent(editor))));
        const captures = Number(ask(() => tracks.live().length))
            + Number(ask(() => connections.live().filter((connection) => ask(() => carriesMedia(connection))).length));
        const watching = [() => played.live().some(isWatched), () => connections.live().some(carriesData),
            () => showsFilm(document)].some((look) => ask(look) === true);
        const sending = now() - givenAt < sendingFor;
        const veto = askUnload === true && ask(vetoesUnload);
        // Spelled out rather than JSON.stringify, which a page's toJSON or a patched JSON object would change.
        return `{"draft":${draft === true},"captures":${captures},"watching":${watching},"sending":${sending},`
            + `"veto":${veto === true}}`;
    };

    Object.defineProperty(window, "__commsHubState", { value: state, enumerable: false, writable: false, configurable: false });
    ask(attach);
})();
