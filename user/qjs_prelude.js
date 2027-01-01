// StatkyOS WebDeck DOM prelude (runs once per page in QuickJS).
(function () {
  var G = globalThis;
  var __cache = new Map();
  function wrap(n) {
    if (!n) return null;
    var k = n.__uid();
    var c = __cache.get(k);
    if (c) return c;
    __cache.set(k, n);
    return n;
  }
  G.__wrap = wrap;
  var P = G.__NodeProto;

  function trim(s) { return String(s).replace(/^\s+|\s+$/g, ''); }
  function lower(s) { return String(s).toLowerCase(); }
  function splitClasses(s) {
    s = trim(s || '');
    return s ? s.split(/\s+/) : [];
  }
  function hasClass(el, c) {
    var a = splitClasses(el.getAttribute('class'));
    for (var i = 0; i < a.length; i++) if (a[i] === c) return true;
    return false;
  }

  // -------- Node properties --------
  function defProp(obj, name, get, set) {
    try {
      Object.defineProperty(obj, name, { get: get, set: set, configurable: true });
    } catch (e) {}
  }
  defProp(P, 'nodeType', function () { return this.__type(); });
  defProp(P, 'tagName', function () { return this.__tag(); });
  defProp(P, 'nodeName', function () { return this.__tag(); });
  defProp(P, 'nodeValue', function () { return this.__type() === 3 ? this.__owntext() : null; },
    function (v) { if (this.__type() === 3) this.__settext(String(v)); });
  defProp(P, 'id', function () { return this.__getAttr('id') || ''; },
    function (v) { this.__setAttr('id', String(v)); });
  defProp(P, 'className', function () { return this.__getAttr('class') || ''; },
    function (v) { this.__setAttr('class', String(v)); });
  defProp(P, 'href', function () { return this.__getAttr('href') || ''; },
    function (v) { this.__setAttr('href', String(v)); });
  defProp(P, 'title', function () { return this.__getAttr('title') || ''; },
    function (v) { this.__setAttr('title', String(v)); });

  function textOf(n) {
    if (!n) return '';
    var ty = n.nodeType;
    if (ty === 3) return n.__owntext();
    var s = '';
    var cs = n.childNodes;
    for (var i = 0; i < cs.length; i++) s += textOf(cs[i]);
    return s;
  }
  defProp(P, 'textContent', function () { return textOf(this); },
    function (v) { this.__settext(v == null ? '' : String(v)); });
  defProp(P, 'innerText', function () { return textOf(this); },
    function (v) { this.__settext(v == null ? '' : String(v)); });

  function escHtml(s) {
    return String(s).replace(/&/g, '&amp;').replace(/</g, '&lt;').replace(/>/g, '&gt;');
  }
  function escAttr(s) {
    return escHtml(s).replace(/"/g, '&quot;');
  }
  var VOID = { area: 1, base: 1, br: 1, col: 1, embed: 1, hr: 1, img: 1, input: 1, link: 1, meta: 1, param: 1, source: 1, track: 1, wbr: 1 };
  function serialize(n) {
    if (!n) return '';
    var ty = n.nodeType;
    if (ty === 3) return escHtml(n.__owntext());
    if (ty !== 1) return '';
    var t = lower(n.tagName), s = '<' + t;
    var id = n.getAttribute('id'); if (id !== null && id !== '') s += ' id="' + escAttr(id) + '"';
    var cl = n.getAttribute('class'); if (cl !== null && cl !== '') s += ' class="' + escAttr(cl) + '"';
    var st = n.getAttribute('style'); if (st !== null && st !== '') s += ' style="' + escAttr(st) + '"';
    var href = n.getAttribute('href'); if (href !== null && href !== '') s += ' href="' + escAttr(href) + '"';
    var w = n.getAttribute('width'); if (w !== null && w !== '') s += ' width="' + escAttr(w) + '"';
    var h = n.getAttribute('height'); if (h !== null && h !== '') s += ' height="' + escAttr(h) + '"';
    s += '>';
    if (VOID[t]) return s;
    var cs = n.childNodes;
    for (var i = 0; i < cs.length; i++) s += serialize(cs[i]);
    return s + '</' + t + '>';
  }
  defProp(P, 'innerHTML', function () { return serialize(this); },
    function (v) { this.__setHtml(v == null ? '' : String(v)); });
  defProp(P, 'outerHTML', function () { return serialize(this); });

  // -------- Tree traversal --------
  defProp(P, 'childNodes', function () {
    var a = this.__children(false), r = [];
    for (var i = 0; i < a.length; i++) r.push(wrap(a[i]));
    return r;
  });
  defProp(P, 'children', function () {
    var a = this.__children(true), r = [];
    for (var i = 0; i < a.length; i++) r.push(wrap(a[i]));
    return r;
  });
  defProp(P, 'parentNode', function () { return wrap(this.__parent()); });
  defProp(P, 'parentElement', function () { return wrap(this.__parent()); });
  defProp(P, 'firstChild', function () { var c = this.childNodes; return c.length ? c[0] : null; });
  defProp(P, 'lastChild', function () { var c = this.childNodes; return c.length ? c[c.length - 1] : null; });
  defProp(P, 'firstElementChild', function () { var c = this.children; return c.length ? c[0] : null; });
  defProp(P, 'lastElementChild', function () { var c = this.children; return c.length ? c[c.length - 1] : null; });
  defProp(P, 'nextSibling', function () { return wrap(this.__next()); });
  defProp(P, 'previousSibling', function () { return wrap(this.__prev()); });
  defProp(P, 'nextElementSibling', function () {
    var n = this.__next(); while (n && n.__type() !== 1) n = n.__next(); return wrap(n);
  });
  defProp(P, 'previousElementSibling', function () {
    var n = this.__prev(); while (n && n.__type() !== 1) n = n.__prev(); return wrap(n);
  });
  P.appendChild = function (c) {
    if (!c) throw new TypeError('appendChild: invalid node');
    this.__append(c);
    return c;
  };
  P.insertBefore = function (c, ref) {
    if (!c) throw new TypeError('insertBefore: invalid node');
    if (ref) this.__insert(c, ref); else this.__append(c);
    return c;
  };
  P.removeChild = function (c) {
    if (!c) throw new TypeError('removeChild: invalid node');
    this.__removeChild(c);
    return c;
  };
  P.remove = function () { this.__remove(); };
  P.hasChildNodes = function () { return this.childNodes.length > 0; };
  P.contains = function (other) {
    var n = other;
    while (n) { if (n === this) return true; n = n.parentNode; }
    return false;
  };

  // -------- Attributes / classes --------
  P.getAttribute = function (name) { return this.__getAttr(String(name)); };
  P.setAttribute = function (name, val) { this.__setAttr(String(name), val == null ? '' : String(val)); };
  P.removeAttribute = function (name) { this.__removeAttr(String(name)); };
  P.hasAttribute = function (name) { return this.__hasAttr(String(name)); };
  P.getAttributeNS = function (ns, name) { return this.__getAttr(String(name)); };
  P.setAttributeNS = function (ns, name, val) { this.__setAttr(String(name), val == null ? '' : String(val)); };
  defProp(P, 'classList', function () {
    var el = this;
    function list() { return splitClasses(el.getAttribute('class')); }
    function save(a) { el.setAttribute('class', a.join(' ')); }
    return {
      add: function () {
        var a = list();
        for (var i = 0; i < arguments.length; i++) if (a.indexOf(String(arguments[i])) < 0) a.push(String(arguments[i]));
        save(a);
      },
      remove: function () {
        var a = list();
        for (var i = 0; i < arguments.length; i++) {
          var k = a.indexOf(String(arguments[i]));
          if (k >= 0) a.splice(k, 1);
        }
        save(a);
      },
      toggle: function (c, force) {
        c = String(c);
        var has = list().indexOf(c) >= 0;
        if (force === true) { if (!has) this.add(c); return true; }
        if (force === false) { if (has) this.remove(c); return false; }
        if (has) { this.remove(c); return false; }
        this.add(c); return true;
      },
      contains: function (c) { return list().indexOf(String(c)) >= 0; },
      item: function (i) { return list()[i] || null; },
      forEach: function (fn, self) { list().forEach(function (v, i) { fn.call(self, v, i, list()); }); },
      get length() { return list().length; },
      toString: function () { return el.getAttribute('class') || ''; }
    };
  }, function (v) { this.setAttribute('class', String(v)); });

  // -------- style (Proxy over inline CSS text) --------
  var UNITLESS = { opacity: 1, zIndex: 1, fontWeight: 1, lineHeight: 1, flex: 1, flexGrow: 1, flexShrink: 1, order: 1, zoom: 1, columnCount: 1 };
  function cssName(k) {
    if (k === 'cssFloat') return 'float';
    return String(k).replace(/[A-Z]/g, function (m) { return '-' + m.toLowerCase(); });
  }
  function makeStyle(el) {
    var api = {
      setProperty: function (p, v, pri) { if (v == null) v = ''; el.__styleSet(String(p), String(v)); },
      removeProperty: function (p) { var old = el.__styleGet(String(p)); el.__styleSet(String(p), ''); return old || ''; },
      getPropertyValue: function (p) { return el.__styleGet(String(p)) || ''; },
      item: function (i) { return ''; }
    };
    return new Proxy(api, {
      get: function (t, k) {
        if (typeof k !== 'string') return t[k];
        if (k in t) return t[k];
        if (k === 'cssText') return el.__styleGet('') || '';
        return el.__styleGet(cssName(k)) || '';
      },
      set: function (t, k, v) {
        if (k === 'cssText') { el.__styleSet('', v == null ? '' : String(v)); return true; }
        if (k === 'setProperty' || k === 'removeProperty' || k === 'getPropertyValue') { t[k] = v; return true; }
        var val = v == null ? '' : String(v);
        if (typeof v === 'number' && !UNITLESS[k] && v !== 0) val = v + 'px';
        el.__styleSet(cssName(k), val);
        return true;
      }
    });
  }
  defProp(P, 'style', function () {
    if (!this.__styleObj) this.__styleObj = makeStyle(this);
    return this.__styleObj;
  }, function (v) { this.__styleSet('', v == null ? '' : String(v)); });

  // -------- Query selectors --------
  function matchSimple(el, s) {
    var i = 0, n = s.length;
    while (i < n && /\s/.test(s[i])) i++;
    if (i >= n) return false;
    if (s[i] !== '*') {
      var m = /^[a-zA-Z0-9_-]+/.exec(s.slice(i));
      if (m) {
        if (lower(el.tagName) !== lower(m[0])) return false;
        i += m[0].length;
      }
    } else i++;
    while (i < n) {
      var ch = s[i];
      if (ch === '#') {
        var m1 = /^[a-zA-Z0-9_-]+/.exec(s.slice(i + 1));
        if (!m1) return false;
        if ((el.id || '') !== m1[0]) return false;
        i += 1 + m1[0].length;
      } else if (ch === '.') {
        var m2 = /^[a-zA-Z0-9_-]+/.exec(s.slice(i + 1));
        if (!m2) return false;
        if (!hasClass(el, m2[0])) return false;
        i += 1 + m2[0].length;
      } else if (ch === '[') {
        var j = i + 1, q = 0;
        for (; j < n; j++) {
          if (q) { if (s[j] === '\\') j++; else if (s[j] === q) q = 0; }
          else if (s[j] === '"' || s[j] === "'") q = s[j];
          else if (s[j] === ']') break;
        }
        if (j >= n) return false;
        var inner = trim(s.slice(i + 1, j)), am = /^([a-zA-Z0-9_:-]+)\s*(?:([~^$*|]?=)\s*([\s\S]*))?$/.exec(inner);
        if (!am) return false;
        var av = el.getAttribute(am[1]);
        if (am[2]) {
          var want = trim(am[3] || '');
          if ((want[0] === '"' && want[want.length - 1] === '"') || (want[0] === "'" && want[want.length - 1] === "'")) want = want.slice(1, -1);
          if (av === null || av === undefined) return false;
          if (am[2] === '=' && av !== want) return false;
          if (am[2] === '^=' && av.indexOf(want) !== 0) return false;
          if (am[2] === '$=' && av.slice(-want.length) !== want) return false;
          if (am[2] === '*=' && av.indexOf(want) < 0) return false;
          if (am[2] === '~=' && splitClasses(av).indexOf(want) < 0) return false;
          if (am[2] === '|=' && av !== want && av.indexOf(want + '-') !== 0) return false;
        } else if (av === null || av === undefined) return false;
        i = j + 1;
      } else if (ch === ':') {
        i++;
        if (s[i] === ':') i++;
        var m3 = /^[a-zA-Z-]+/.exec(s.slice(i));
        if (!m3) return false;
        var pn = lower(m3[0]); i += m3[0].length;
        var arg = null;
        if (s[i] === '(') {
          var d = 1, k = i + 1;
          for (; k < n && d; k++) {
            if (s[k] === '(') d++;
            else if (s[k] === ')') d--;
          }
          arg = s.slice(i + 1, k - 1); i = k;
        }
        if (pn === 'not') { if (matchCompound(el, arg || '')) return false; }
        else if (pn === 'first-child') { if (el.previousElementSibling) return false; }
        else if (pn === 'last-child') { if (el.nextElementSibling) return false; }
        else if (pn === 'only-child') { if (el.previousElementSibling || el.nextElementSibling) return false; }
        else if (pn === 'empty') { if (el.childNodes.length) return false; }
        else if (pn === 'root') { if (lower(el.tagName) !== 'html') return false; }
        else if (pn === 'nth-child' || pn === 'nth-of-type') {
          var idx = 1, sib = el.previousElementSibling;
          while (sib) { idx++; sib = sib.previousElementSibling; }
          var a = trim(arg || '').replace(/\s+/g, '').toLowerCase();
          var anb = /^([0-9]*)n(?:([+-][0-9]+))?$/.exec(a);
          if (a === 'odd') { if (idx % 2 !== 1) return false; }
          else if (a === 'even') { if (idx % 2 !== 0) return false; }
          else if (anb) {
            var A = anb[1] === '' ? 1 : (anb[1] === '-' ? -1 : parseInt(anb[1], 10));
            var B = anb[2] ? parseInt(anb[2], 10) : 0;
            if (A === 0) { if (idx !== B) return false; }
            else { var t = idx - B; if (t % A !== 0 || t / A < 0) return false; }
          } else if (parseInt(a, 10) !== idx) return false;
        }
        else if (pn === 'checked') { if (!el.hasAttribute('checked')) return false; }
        else if (pn === 'disabled') { return false; }
        else if (pn === 'hover' || pn === 'active' || pn === 'focus') { return false; }
        else return false;
      } else {
        return false;
      }
    }
    return true;
  }
  function matchCompound(el, s) {
    if (el.nodeType !== 1) return false;
    var parts = [], buf = '', d = 0, q = 0;
    for (var i = 0; i < s.length; i++) {
      var c = s[i];
      if (q) { buf += c; if (c === '\\' && i + 1 < s.length) { buf += s[++i]; } else if (c === q) q = 0; continue; }
      if (c === '"' || c === "'") { q = c; buf += c; continue; }
      if (c === '(' || c === '[') d++;
      else if (c === ')' || c === ']') d--;
      if (d === 0 && /\s/.test(c)) {
        if (buf) { parts.push(buf); buf = ''; }
      } else buf += c;
    }
    if (buf) parts.push(buf);
    for (var k = 0; k < parts.length; k++) if (!matchSimple(el, parts[k])) return false;
    return true;
  }
  function parseSelector(sel) {
    // returns array of selector lists split by top-level comma
    var out = [], buf = '', d = 0, q = 0;
    for (var i = 0; i < sel.length; i++) {
      var c = sel[i];
      if (q) { buf += c; if (c === '\\' && i + 1 < sel.length) buf += sel[++i]; else if (c === q) q = 0; continue; }
      if (c === '"' || c === "'") { q = c; buf += c; continue; }
      if (c === '(' || c === '[') d++;
      else if (c === ')' || c === ']') d--;
      if (d === 0 && c === ',') { out.push(buf); buf = ''; } else buf += c;
    }
    if (buf) out.push(buf);
    return out;
  }
  function parseComplex(sel) {
    var parts = [], buf = '', d = 0, q = 0, comb = ' ';
    function flush() {
      var t = trim(buf); buf = '';
      if (t) { parts.push({ comb: comb, sel: t }); comb = ' '; }
    }
    for (var i = 0; i < sel.length; i++) {
      var c = sel[i];
      if (q) { buf += c; if (c === '\\' && i + 1 < sel.length) buf += sel[++i]; else if (c === q) q = 0; continue; }
      if (c === '"' || c === "'") { q = c; buf += c; continue; }
      if (c === '(' || c === '[') { d++; buf += c; continue; }
      if (c === ')' || c === ']') { d--; buf += c; continue; }
      if (d === 0 && /\s/.test(c)) { flush(); continue; }
      if (d === 0 && (c === '>' || c === '+' || c === '~')) {
        flush(); comb = c; continue;
      }
      buf += c;
    }
    flush();
    return parts;
  }
  function matchComplex(el, parts, idx) {
    if (!el || el.nodeType !== 1) return false;
    if (!matchCompound(el, parts[idx].sel)) return false;
    if (idx === 0) return true;
    var comb = parts[idx].comb;
    if (comb === '>') { return matchComplex(el.parentElement, parts, idx - 1); }
    if (comb === '+') { return matchComplex(el.previousElementSibling, parts, idx - 1); }
    if (comb === '~') {
      var p = el.previousElementSibling;
      while (p) { if (matchComplex(p, parts, idx - 1)) return true; p = p.previousElementSibling; }
      return false;
    }
    var a = el.parentElement;
    while (a) { if (matchComplex(a, parts, idx - 1)) return true; a = a.parentElement; }
    return false;
  }
  function matchesSel(el, sel) {
    var list = parseSelector(sel);
    for (var i = 0; i < list.length; i++) {
      var parts = parseComplex(list[i]);
      if (parts.length && matchComplex(el, parts, parts.length - 1)) return true;
    }
    return false;
  }
  P.matches = function (sel) { return matchesSel(this, String(sel)); };
  P.matchesSelector = P.matches;
  P.closest = function (sel) {
    var n = this;
    while (n && n.nodeType === 1) { if (matchesSel(n, String(sel))) return n; n = n.parentElement; }
    return null;
  };
  function descendants(root) {
    var out = [], stack = [];
    var cs = root.childNodes;
    for (var i = cs.length - 1; i >= 0; i--) stack.push(cs[i]);
    while (stack.length) {
      var n = stack.pop();
      if (n.nodeType === 1) out.push(n);
      var c2 = n.childNodes;
      for (var j = c2.length - 1; j >= 0; j--) stack.push(c2[j]);
    }
    return out;
  }
  function queryAll(root, sel) {
    var all = root === document ? __dom.all().map(wrap) : descendants(root);
    var out = [];
    sel = String(sel);
    for (var i = 0; i < all.length; i++) if (matchesSel(all[i], sel)) out.push(all[i]);
    return out;
  }
  P.querySelector = function (sel) { var a = queryAll(this, sel); return a.length ? a[0] : null; };
  P.querySelectorAll = function (sel) { return queryAll(this, sel); };
  P.getElementsByTagName = function (tag) {
    tag = lower(tag); var all = descendants(this), out = [];
    for (var i = 0; i < all.length; i++) if (tag === '*' || lower(all[i].tagName) === tag) out.push(all[i]);
    return out;
  };
  P.getElementsByClassName = function (names) {
    var req = splitClasses(names), all = descendants(this), out = [];
    for (var i = 0; i < all.length; i++) {
      var ok = true;
      for (var j = 0; j < req.length; j++) if (!hasClass(all[i], req[j])) { ok = false; break; }
      if (ok) out.push(all[i]);
    }
    return out;
  };

  // -------- Events --------
  function addListener(obj, type, fn, once) {
    if (!obj || typeof fn !== 'function') return;
    if (!obj.__ev) {
      try { obj.__ev = {}; } catch (e) { return; }
    }
    var arr = obj.__ev[type] || (obj.__ev[type] = []);
    arr.push({ fn: fn, once: !!once });
  }
  function removeListener(obj, type, fn) {
    var a = obj && obj.__ev && obj.__ev[type];
    if (!a) return;
    for (var i = a.length - 1; i >= 0; i--) if (a[i].fn === fn) a.splice(i, 1);
  }
  function makeEvent(type, target, extra) {
    var ev = { type: type, target: target, currentTarget: target, defaultPrevented: false,
      preventDefault: function () { this.defaultPrevented = true; },
      stopPropagation: function () {}, stopImmediatePropagation: function () {} };
    if (extra) for (var k in extra) ev[k] = extra[k];
    return ev;
  }
  function fire(obj, type, extra) {
    var ev = makeEvent(type, obj, extra);
    var h = null;
    try { h = obj['on' + type]; } catch (e) {}
    if (typeof h === 'function') { try { h.call(obj, ev); } catch (e) {} }
    var a = obj && obj.__ev && obj.__ev[type];
    if (a) {
      a = a.slice();
      for (var i = 0; i < a.length; i++) {
        if (a[i].once) removeListener(obj, type, a[i].fn);
        try { a[i].fn.call(obj, ev); } catch (e) {}
      }
    }
  }
  P.addEventListener = function (type, fn, opts) {
    addListener(this, String(type), fn, opts === true || (opts && opts.once));
  };
  P.removeEventListener = function (type, fn) { removeListener(this, String(type), fn); };
  P.dispatchEvent = function (ev) {
    if (!ev || !ev.type) return true;
    if (!ev.target) ev.target = this;
    ev.currentTarget = this;
    var h = this['on' + ev.type];
    if (typeof h === 'function') { try { h.call(this, ev); } catch (e) {} }
    var a = this.__ev && this.__ev[ev.type];
    if (a) {
      a = a.slice();
      for (var i = 0; i < a.length; i++) { try { a[i].fn.call(this, ev); } catch (e) {} }
    }
    return !ev.defaultPrevented;
  };
  P.click = function () { fire(this, 'click'); };
  P.focus = function () {};
  P.blur = function () {};
  P.scrollIntoView = function () {};
  P.getBoundingClientRect = function () { return { left: 0, top: 0, right: 0, bottom: 0, width: 0, height: 0, x: 0, y: 0 }; };

  // -------- Document / Window --------
  function onDoc(type, fn, opts) { addListener(document, String(type), fn, opts === true || (opts && opts.once)); }
  var document = {
    nodeType: 9,
    nodeName: '#document',
    readyState: 'complete',
    compatMode: 'CSS1Compat',
    characterSet: 'UTF-8',
    contentType: 'text/html',
    get title() { return __dom.title(); },
    set title(v) { __dom.setTitle(v == null ? '' : String(v)); },
    getElementById: function (id) { return wrap(__dom.byId(String(id))); },
    querySelector: function (sel) { var a = queryAll(document, sel); return a.length ? a[0] : null; },
    querySelectorAll: function (sel) { return queryAll(document, sel); },
    getElementsByTagName: function (tag) {
      tag = lower(tag); var all = __dom.all().map(wrap), out = [];
      for (var i = 0; i < all.length; i++) if (tag === '*' || lower(all[i].tagName) === tag) out.push(all[i]);
      return out;
    },
    getElementsByClassName: function (names) {
      var req = splitClasses(names), all = __dom.all().map(wrap), out = [];
      for (var i = 0; i < all.length; i++) {
        var ok = true;
        for (var j = 0; j < req.length; j++) if (!hasClass(all[i], req[j])) { ok = false; break; }
        if (ok) out.push(all[i]);
      }
      return out;
    },
    getElementsByName: function (name) { return []; },
    createElement: function (tag) { return wrap(__dom.create(String(tag))); },
    createElementNS: function (ns, tag) { return wrap(__dom.create(String(tag))); },
    createTextNode: function (text) { return wrap(__dom.createText(String(text))); },
    createComment: function (text) { return wrap(__dom.createText('')); },
    createDocumentFragment: function () { return wrap(__dom.create('fragment')); },
    write: function () { for (var i = 0; i < arguments.length; i++) __dom.write(String(arguments[i])); },
    writeln: function () { for (var i = 0; i < arguments.length; i++) __dom.write(String(arguments[i]) + '\n'); },
    addEventListener: function (type, fn, opts) { onDoc(type, fn, opts); },
    removeEventListener: function (type, fn) { removeListener(document, type, fn); },
    dispatchEvent: function (ev) { fire(document, ev && ev.type ? ev.type : 'event', ev); return true; }
  };
  var __cookie = '';
  defProp(document, 'cookie', function () { return __cookie; }, function (v) {
    v = String(v);
    var k = v.split('=')[0];
    var a = __cookie ? __cookie.split(/;\s*/) : [];
    for (var i = a.length - 1; i >= 0; i--) if (a[i].split('=')[0] === k) a.splice(i, 1);
    if (v) a.push(v);
    __cookie = a.join('; ');
  });
  document.URL = ''; document.documentURI = ''; document.referrer = ''; document.domain = '';
  document.inputEncoding = 'UTF-8'; document.charset = 'UTF-8'; document.xmlVersion = null;
  document.scripts = []; document.forms = []; document.images = []; document.links = [];
  document.currentScript = null; document.hidden = false; document.visibilityState = 'visible';
  defProp(document, 'body', function () { return wrap(__dom.root('body')); });
  defProp(document, 'head', function () { return wrap(__dom.root('head')); });
  defProp(document, 'documentElement', function () { return wrap(__dom.root('html')); });
  defProp(document, 'activeElement', function () { return document.body; });
  document.defaultView = null;

  function Event(type, init) { this.type = String(type); if (init) for (var k in init) this[k] = init[k]; }
  Event.prototype.preventDefault = function () { this.defaultPrevented = true; };
  Event.prototype.stopPropagation = function () {};

  // global window object
  G.window = G;
  G.self = G;
  G.top = G;
  G.parent = G;
  G.document = document;
  document.defaultView = G;
  G.Event = Event;
  G.CustomEvent = Event;
  G.addEventListener = function (type, fn, opts) { addListener(G, String(type), fn, opts === true || (opts && opts.once)); };
  G.removeEventListener = function (type, fn) { removeListener(G, String(type), fn); };
  G.dispatchEvent = function (ev) { if (ev && ev.type) fire(G, ev.type, ev); return true; };
  G.console = {
    log: function () {}, info: function () {}, warn: function () {}, error: function () {},
    debug: function () {}, trace: function () {}, dir: function () {}, time: function () {}, timeEnd: function () {}
  };
  G.alert = function () {};
  G.confirm = function () { return false; };
  G.prompt = function () { return null; };
  G.navigator = { userAgent: 'Mozilla/5.0 (Linux; U; Android 4.0.3; en-us; Galaxy Nexus Build/IML74K) AppleWebKit/534.30 (KHTML, like Gecko) Version/4.0 Mobile Safari/534.30', appName: 'Netscape', appVersion: '5.0', platform: 'Linux armv7l', language: 'zh-CN', languages: ['zh-CN', 'zh'], cookieEnabled: true, onLine: true, doNotTrack: null, vendor: '', maxTouchPoints: 0, hardwareConcurrency: 4 };
  G.name = ''; G.screenX = 0; G.screenY = 0; G.outerWidth = 840; G.outerHeight = 476;
  G.devicePixelRatio = 1; G.opener = null; G.closed = false; G.status = '';
  G.location = { href: '', protocol: 'file:', host: '', hostname: '', pathname: '', search: '', hash: '', reload: function () {}, assign: function () {}, replace: function () {} };
  G.screen = { width: 840, height: 476, availWidth: 840, availHeight: 476 };
  G.innerWidth = 840; G.innerHeight = 476; G.outerWidth = 840; G.outerHeight = 476;
  G.pageXOffset = 0; G.pageYOffset = 0; G.scrollX = 0; G.scrollY = 0;
  G.scrollTo = function () {}; G.scrollBy = function () {}; G.scroll = function () {};
  var __perfStart = Date.now ? Date.now() : 1798416000000;
  G.performance = {
    now: function () { try { return Math.max(0, Date.now() - __perfStart); } catch (e) { return 0; } },
    timing: { navigationStart: __perfStart, fetchStart: __perfStart, domainLookupStart: __perfStart, domainLookupEnd: __perfStart,
      connectStart: __perfStart, connectEnd: __perfStart, requestStart: __perfStart, responseStart: __perfStart, responseEnd: __perfStart,
      domLoading: __perfStart, domInteractive: __perfStart, domContentLoadedEventStart: __perfStart, domContentLoadedEventEnd: __perfStart,
      domComplete: __perfStart, loadEventStart: __perfStart, loadEventEnd: __perfStart, redirectStart: 0, redirectEnd: 0, unloadEventStart: 0, unloadEventEnd: 0 },
    navigation: { type: 0, redirectCount: 0, TYPE_NAVIGATE: 0, TYPE_RELOAD: 1 },
    timeOrigin: __perfStart,
    getEntries: function () { return []; }, getEntriesByType: function () { return []; }, getEntriesByName: function () { return []; },
    mark: function () {}, measure: function () {}, clearMarks: function () {}, clearMeasures: function () {}, clearResourceTimings: function () {},
    setResourceTimingBufferSize: function () {}, toJSON: function () { return {}; }
  };
  var __storage = {};
  G.localStorage = {
    getItem: function (k) { k = String(k); return Object.prototype.hasOwnProperty.call(__storage, k) ? __storage[k] : null; },
    setItem: function (k, v) { __storage[String(k)] = String(v); },
    removeItem: function (k) { delete __storage[String(k)]; },
    clear: function () { __storage = {}; },
    key: function (i) { var ks = Object.keys(__storage); return i >= 0 && i < ks.length ? ks[i] : null; },
    get length() { return Object.keys(__storage).length; }
  };
  G.sessionStorage = G.localStorage;

  var __timers = [];
  G.setTimeout = function (fn, ms) {
    var args = Array.prototype.slice.call(arguments, 2);
    __timers.push(typeof fn === 'function' ? function () { fn.apply(G, args); } : function () { if (typeof fn === 'string') (0, eval)(fn); });
    return __timers.length;
  };
  G.clearTimeout = function (id) {};
  G.setInterval = function () { return 0; };
  G.clearInterval = function () {};
  G.requestAnimationFrame = function (fn) {
    __timers.push(function () { try { fn(Date.now()); } catch (e) {} });
    return __timers.length;
  };
  G.cancelAnimationFrame = function () {};
  G.queueMicrotask = function (fn) { if (typeof fn === 'function') __timers.push(fn); };
  G.__runTimers = function () {
    for (var k = 0; k < 12 && __timers.length; k++) {
      var f = __timers.shift();
      if (typeof f === 'function') { try { f(); } catch (e) {} }
    }
  };
  G.__dispatchReady = function () {
    fire(document, 'DOMContentLoaded');
    fire(G, 'DOMContentLoaded');
    fire(document, 'readystatechange');
    fire(G, 'load');
    if (typeof G.onload === 'function') { try { G.onload(makeEvent('load', G)); } catch (e) {} }
  };
})();