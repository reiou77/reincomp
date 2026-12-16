#pragma once

namespace bunker::windows {
// WebView2 installs this before page scripts, including on each replacement
// of the overview's sandboxed srcdoc. No DOM access across the frame boundary.
inline constexpr wchar_t bunkerNavigation[] = LR"js(
(() => {
  const framed = window !== top;
  if (framed && (parent !== top || location.href !== 'about:srcdoc')) return;
  const controls = 'button, a[href], input:not([type=hidden]), select, textarea, summary, ' +
                   '[role=button], [role=tab], [role=switch], [tabindex]';
  let current, style;

  function clear() {
    current?.removeAttribute('data-reincomp-focus');
    current = null;
  }
  function mark(el) {
    clear();
    if (!el) return;
    if (!style) {
      // The overview accepts only its hashed style tag. Use the CSSOM
      // without changing that policy or rewriting the page's own styles.
      style = new CSSStyleSheet();
      style.replaceSync('[data-reincomp-focus] { outline: 3px solid #ffe28b !important; ' +
        'outline-offset: -4px !important; box-shadow: inset 0 0 0 6px #29271f !important; }');
      document.adoptedStyleSheets = [...document.adoptedStyleSheets, style];
    }
    current = el;
    el.setAttribute('data-reincomp-focus', '');
    // Chromium restricts programmatic focus in a sandboxed cross-origin
    // document. The overview uses the same highlight and direct activation.
    if (!framed) el.focus({preventScroll:true});
    el.scrollIntoView({block:'nearest', inline:'nearest', behavior:'instant'});
  }
  function available(el) {
    if (el.matches(':disabled, [tabindex="-1"]:not(button, input, select, textarea, a, [role=tab])') ||
        el.closest('[hidden], [inert], [aria-hidden=true], [aria-disabled=true]')) return false;
    const box = el.getBoundingClientRect();
    if (!box.width || !box.height) return false;
    const css = getComputedStyle(el);
    return css.visibility === 'visible' && css.pointerEvents !== 'none';
  }
  function scope() {
    const dialogs = document.querySelectorAll('dialog[open], [role=dialog][aria-modal=true]');
    return [...dialogs].reverse().find(available) || document.querySelector('#v-programs.v-open') || document;
  }
  // Prefer controls in the same row or column. Compare facing edges, so
  // cards of different sizes still lead to their immediate neighbours.
  function nearest(items, action) {
    const horizontal = action === 'left' || action === 'right';
    const sign = action === 'left' || action === 'up' ? -1 : 1;
    const rect = el => {
      const {x, y, width:w, height:h} = el.getBoundingClientRect();
      return horizontal ? [x+w/2, y+h/2, w/2, h/2] : [y+h/2, x+w/2, h/2, w/2];
    };
    const [x, y, w, h] = rect(current);
    let best = current, score = Infinity;
    for (const el of items) {
      const [cx, cy, cw, ch] = rect(el);
      const distance = sign * (cx - x);
      if (distance < Math.min(w, cw)) continue;
      const cross = Math.abs(cy-y);
      const gap = Math.max(0, distance-w-cw);
      const offset = Math.max(0, cross-h-ch);
      const cost = gap + 2*offset + 0.35*cross + 0.1*distance;
      if (cost < score) { best = el; score = cost; }
    }
    return best;
  }
  function adjust(el, step) {
    if (el.matches('select')) {
      const options = [...el.options].filter(o => !o.matches(':disabled, [hidden]'));
      const next = options[options.indexOf(el.selectedOptions[0]) + step];
      if (!next) return;
      next.selected = true;
    } else {
      const old = el.value;
      if (step > 0) el.stepUp(); else el.stepDown();
      if (el.value === old) return;
    }
    for (const type of ['input', 'change']) el.dispatchEvent(new Event(type, {bubbles:true}));
  }
  function back(root) {
    const event = new KeyboardEvent('keydown', {key:'Escape', code:'Escape', bubbles:true, cancelable:true});
    if (!(document.activeElement || document).dispatchEvent(event)) return;
    if (root.matches?.('dialog[open]')) {
      if (root.requestClose) root.requestClose(); else root.close();
    } else if (root === document && !framed) {
      const link = [...document.querySelectorAll('.v-return, a[href="/bunker/close"]')].find(available);
      if (link) link.click();
      else location.assign('/bunker/desktop-toggle');
    }
  }
  function handle(command) {
    if (typeof command !== 'string' || !command.startsWith('pad-') || !document.body) return;
    const action = command.slice(4);
    const root = scope();
    const overview = !framed && document.querySelector('iframe#overview:not([hidden]):not([inert])');
    if (overview && (root === document || action === 'pointer')) {
      // Only the current overview gets actions, never the update worker
      // or the outgoing frame kept briefly for the crossfade.
      overview.contentWindow.postMessage(command, '*');
      clear();
      return;
    }
    if (action === 'pointer') return clear();
    if (action === 'back') {
      back(root);
      if (scope() !== root) {
        const active = document.activeElement;
        mark(active?.matches(controls) && available(active) ? active : null);
      }
      return;
    }
    const items = [...root.querySelectorAll(controls)].filter(available);
    if (!items.includes(current)) {
      // Re-establish focus after a navigation or rerender. Never click an
      // arbitrary replacement for a control that disappeared under the user.
      mark(items.includes(document.activeElement) ? document.activeElement :
           items.find(el => el.matches('[data-go=programs], [data-program]')) || items[0]);
      return;
    }
    if (action === 'activate') {
      if (current.matches('select')) adjust(current, 1);
      else current.click();
      const next = scope();
      if (next !== root) {
        const options = [...next.querySelectorAll(controls)].filter(available);
        mark(options.includes(document.activeElement) ? document.activeElement : options[0]);
      } else if (!current?.isConnected || !available(current)) clear();
    } else if ((action === 'left' || action === 'right') && current.matches('input[type=range], select')) {
      adjust(current, action === 'right' ? 1 : -1);
    } else {
      mark(nearest(items, action));
    }
  }
  addEventListener('pointerdown', clear, true);
  addEventListener('keydown', e => { if (e.isTrusted) clear(); }, true);
  if (framed) {
    addEventListener('message', e => { if (e.source === parent) handle(e.data); });
  } else {
    window.chrome?.webview?.addEventListener('message', e => {
      if (e.data?.type === 'bunker-visibility' && !e.data.visible) handle('pad-pointer');
      else handle(e.data);
    });
  }
})();
)js";
} // namespace bunker::windows
