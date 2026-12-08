/* Convert image-bearing clipboard data into self-contained Markdown where bytes are available. */
(function () {
  'use strict';
  var RV = window.RV = window.RV || {};
  var MAX_EMBEDDED = 3 * 1024 * 1024;
  var MAX_HTML = 8 * 1024 * 1024;
  var MAX_IMAGES = 24;
  var raster = /^image\/(?:png|jpeg|gif|webp|bmp|avif|x-icon|vnd\.microsoft\.icon)$/i;
  var formats = { png: 'png', jpg: 'jpeg', jpeg: 'jpeg', gif: 'gif', webp: 'webp', bmp: 'bmp', avif: 'avif', ico: 'x-icon', svg: 'svg+xml' };
  var blocks = new Set(['address', 'article', 'aside', 'div', 'dl', 'dt', 'dd', 'figure', 'figcaption', 'footer', 'header',
    'main', 'nav', 'p', 'section', 'table', 'tr']);
  var ignored = new Set(['base', 'script', 'style', 'template', 'iframe', 'object', 'embed', 'button', 'input',
    'textarea', 'head', 'title', 'meta', 'link', 'noscript']);
  var tick = String.fromCharCode(96), markdownEscapes = new RegExp('[\\\\' + tick + '*_\\[\\]<>!|]', 'g');

  function get(transfer, type) {
    try { return transfer.getData(type) || ''; } catch (_) { return ''; }
  }

  function fileType(file) {
    if (file.type) return file.type.toLowerCase();
    var match = /\.([a-z0-9]+)$/i.exec(file.name || '');
    var format = match && formats[match[1].toLowerCase()];
    return format ? 'image/' + format : '';
  }

  function imageFiles(transfer) {
    function image(file) { return file && /^image\//.test(fileType(file)); }
    var files = Array.from(transfer.files || []).filter(image);
    if (files.length) return files;
    return Array.from(transfer.items || []).filter(function (item) { return item.kind === 'file'; }).map(function (item) {
      try { return item.getAsFile(); } catch (_) { return null; }
    }).filter(image);
  }

  function escaped(value) {
    return value.replace(markdownEscapes, '\\$&')
      .replace(/(^|\n)([ ]*)(?=[#>-]|[+~] |[0-9]+[.)] )/g, '$1$2\\');
  }

  function inlineText(value) { return escaped(value.replace(/\s+/g, ' ')); }

  function target(value) {
    return /[()<> \t]/.test(value) ? '<' + value.replace(/</g, '%3C').replace(/>/g, '%3E') + '>' : value;
  }

  function link(label, url, image) {
    return (image ? '!' : '') + '[' + label + '](' + target(url) + ')';
  }

  function webUrl(value, image) {
    if (value.startsWith('//')) value = 'https:' + value;
    if (!image && value.charAt(0) === '#') return value;
    try {
      var url = new URL(value);
      if (url.username || url.password) return '';
      if (url.protocol === 'https:' || url.protocol === 'http:' && (!image || url.origin === location.origin) ||
          !image && url.protocol === 'mailto:') return url.href;
    } catch (_) { /* A relative or malformed source is not portable. */ }
    return '';
  }

  function fromFile(file, type, text) {
    return new Promise(function (resolve) {
      var reader = new FileReader();
      reader.onload = function () { resolve(typeof reader.result === 'string' ? reader.result : ''); };
      reader.onerror = reader.onabort = function () { resolve(''); };
      if (text) reader.readAsText(file);
      else reader.readAsDataURL(file.type === type ? file : file.slice(0, file.size, type));
    });
  }

  function svgSource(raw) {
    if (!raw || raw.length > MAX_EMBEDDED || !window.DOMPurify) return '';
    var clean = DOMPurify.sanitize(raw, {
      USE_PROFILES: { svg: true, svgFilters: true },
      FORBID_TAGS: ['style', 'foreignObject', 'image', 'a', 'use', 'script', 'animate', 'animateTransform',
        'animateMotion', 'animateColor', 'feImage', 'mpath', 'set'],
      FORBID_ATTR: ['style', 'href', 'xlink:href', 'src', 'srcset'],
      ALLOW_DATA_ATTR: false, RETURN_DOM_FRAGMENT: true
    });
    var svg = clean.firstElementChild;
    if (!svg || svg.localName !== 'svg') return '';
    Array.from(svg.querySelectorAll('*')).concat(svg).forEach(function (element) {
      Array.from(element.attributes).forEach(function (attr) {
        if (/\burl\s*\(/i.test(attr.value) && !/^url\(\s*#[\w:.-]+\s*\)$/i.test(attr.value)) element.removeAttribute(attr.name);
      });
    });
    svg.setAttribute('xmlns', 'http://www.w3.org/2000/svg');
    return 'data:image/svg+xml;charset=utf-8,' + encodeURIComponent(new XMLSerializer().serializeToString(svg));
  }

  function dataSource(value) {
    var match = /^data:(image\/[a-z0-9.+-]+)(?:;(?:charset=utf-8))?(;base64)?,(.*)$/is.exec(value);
    if (!match || value.length > MAX_EMBEDDED) return '';
    var type = match[1].toLowerCase(), base64 = !!match[2];
    if (raster.test(type) && base64) {
      var payload = match[3].replace(/\s/g, '');
      return /^(?:[A-Za-z0-9+/]{4})*(?:[A-Za-z0-9+/]{2}==|[A-Za-z0-9+/]{3}=)?$/.test(payload) && payload
        ? 'data:' + type + ';base64,' + payload : '';
    }
    if (type !== 'image/svg+xml') return '';
    try {
      var raw = base64 ? new TextDecoder().decode(Uint8Array.from(atob(match[3]), function (ch) { return ch.charCodeAt(0); }))
        : decodeURIComponent(match[3]);
      return svgSource(raw);
    } catch (_) { return ''; }
  }

  async function fileSource(file, limit) {
    var type = fileType(file);
    if (!file.size || file.size * 4 / 3 >= limit) return '';
    if (raster.test(type)) return fromFile(file, type);
    if (type === 'image/svg+xml') return svgSource(await fromFile(file, type, true));
    return '';
  }

  async function localBlobSource(href, budget) {
    var timer;
    try {
      var time = budget.deadline - Date.now();
      if (time <= 0 || new URL(href).origin !== location.origin) return '';
      var controller = new AbortController();
      timer = setTimeout(function () { controller.abort(); }, time);
      var response = await fetch(href, { signal: controller.signal, credentials: 'omit' });
      var type = (response.headers.get('Content-Type') || '').split(';')[0].trim();
      if (!response.ok || !response.body || !raster.test(type)) return '';
      var stream = response.body.getReader(), chunks = [], size = 0;
      while (true) {
        var part = await stream.read();
        if (part.done) break;
        size += part.value.byteLength;
        if (size * 4 / 3 > MAX_EMBEDDED - budget.embedded) {
          await stream.cancel();
          return '';
        }
        chunks.push(part.value);
      }
      return await fileSource(new Blob(chunks, { type: type }), MAX_EMBEDDED - budget.embedded);
    } catch (_) { return ''; }
    finally { clearTimeout(timer); }
  }

  function reserve(url, budget) {
    if (!url || !url.startsWith('data:')) return url;
    if (budget.embedded + url.length > MAX_EMBEDDED) return '';
    budget.embedded += url.length;
    return url;
  }

  async function imageMarkdown(image, file, budget) {
    var href = image.href;
    var url = file ? reserve(await fileSource(file, MAX_EMBEDDED - budget.embedded), budget) : '';
    if (!url && image.svg) url = reserve(svgSource(image.svg), budget);
    if (!url && /^data:/i.test(href)) url = reserve(dataSource(href), budget);
    if (!url && /^blob:/i.test(href)) url = reserve(await localBlobSource(href, budget), budget);
    if (!url) url = webUrl(href, true);
    return { text: url ? link(image.alt, url, true) : image.alt, url: url, skipped: !url };
  }

  function markdownImages(plain) {
    if (plain.length > MAX_HTML || plain.indexOf('![') < 0 || !window.marked || !marked.walkTokens) return [];
    var images = [];
    // Keep source offsets rather than re-rendering the rest of already formatted Markdown.
    // Mask code blocks/spans so an identical example inside one is never overwritten.
    var source = plain.replace(/\r\n?/g, '\n'), cursor = 0;
    var tokens;
    try { tokens = marked.lexer(source); } catch (_) { return []; }
    marked.walkTokens(tokens, function (token) {
      if (token.type !== 'image' && token.type !== 'code' && token.type !== 'codespan') return;
      var start = source.indexOf(token.raw, cursor);
      if (start < 0) return;
      cursor = start + token.raw.length;
      if (token.type === 'image') images.push({ start: start, end: cursor, href: token.href, alt: inlineText(token.text || '') });
    });
    return images;
  }

  function imageFromElement(node) {
    var svg = node.localName === 'svg', title = svg && node.querySelector('title');
    return {
      href: svg ? '' : (node.getAttribute('src') || '').trim(),
      alt: inlineText(svg ? node.getAttribute('aria-label') || (title && title.textContent) || ''
        : node.getAttribute('alt') || ''),
      svg: svg ? new XMLSerializer().serializeToString(node) : ''
    };
  }

  function paragraph(content) { return content.trim() ? '\n\n' + content.trim() + '\n\n' : ''; }

  function joinHtml(parts) {
    return parts.reduce(function (output, part) {
      if (/\n\n[ \t]*$/.test(output) && /^\n\n/.test(part)) return output.trimEnd() + '\n\n' + part.replace(/^\n+/, '');
      return output + part;
    }, '');
  }

  function renderHtml(node, images, depth) {
    if (depth > 64) return '';
    if (node.nodeType === 3) return inlineText(node.nodeValue);
    var tag = node.localName;
    if (ignored.has(tag)) return '';
    if (tag === 'img' || tag === 'svg') return images.get(node) || '';
    if (tag === 'br') return '  \n';
    if (tag === 'hr') return paragraph('---');
    if (tag === 'pre' || tag === 'code') {
      var raw = node.textContent, length = tag === 'pre' ? 3 : 1;
      (raw.match(new RegExp(tick + '+', 'g')) || []).forEach(function (match) { length = Math.max(length, match.length + 1); });
      var fence = tick.repeat(length);
      return tag === 'pre' ? paragraph(fence + '\n' + raw.trimEnd() + '\n' + fence) : fence + ' ' + raw.replace(/\n/g, ' ') + ' ' + fence;
    }
    if (tag === 'ol' || tag === 'ul') {
      var start = parseInt(node.getAttribute('start'), 10) || 1;
      var items = Array.from(node.children).filter(function (child) { return child.localName === 'li'; });
      return paragraph(items.map(function (item, index) {
        var marker = tag === 'ol' ? start + index + '. ' : '- ';
        return marker + renderHtml(item, images, depth + 1).trim().replace(/\n/g, '\n' + ' '.repeat(marker.length));
      }).join('\n'));
    }
    var content = joinHtml(Array.from(node.childNodes).map(function (child) { return renderHtml(child, images, depth + 1); }));
    if (tag === 'a') {
      var url = webUrl((node.getAttribute('href') || '').trim(), false);
      return url && content.trim() ? link(content.trim(), url, false) : content;
    }
    var formats = { b: '**', strong: '**', i: '*', em: '*', s: '~~', del: '~~', strike: '~~' };
    if (Object.prototype.hasOwnProperty.call(formats, tag) && content.trim()) return content.replace(/\S(?:[\s\S]*\S)?/, function (value) {
      return formats[tag] + value + formats[tag];
    });
    if (/^h[1-6]$/.test(tag)) return paragraph('#'.repeat(Number(tag[1])) + ' ' + content.trim());
    if (tag === 'blockquote') return paragraph(content.trim().replace(/^/gm, '> '));
    if (tag === 'td' || tag === 'th') return content.trim() + ' ';
    return blocks.has(tag) ? paragraph(content) : content;
  }

  function accessible(href) {
    return !/^(?:blob|file|sandbox|cid|attachment|filesystem|vscode-webview-resource):/i.test(href);
  }

  function selectFiles(images, files) {
    if (images.length === files.length) return files;
    var missing = images.filter(function (image) { return !image.svg && !/^(?:https?:|data:|\/\/)/i.test(image.href); });
    return missing.length === files.length ? images.map(function (image) { return files[missing.indexOf(image)]; }) : [];
  }

  async function paste(plain, markdown, files, fragment, nodes) {
    var budget = { embedded: 0, deadline: Date.now() + 1800 }, skippedImages = 0, text = plain;
    var htmlImages = nodes.slice(0, MAX_IMAGES).map(imageFromElement), filesForHtml = selectFiles(htmlImages, files);
    var rendered = new Map(), resolved = [];
    for (var i = 0; i < htmlImages.length; i++) {
      var result = await imageMarkdown(htmlImages[i], filesForHtml[i], budget);
      if (result.skipped) skippedImages++;
      resolved.push(result);
      rendered.set(nodes[i], result.text);
    }
    if (fragment && nodes.length) {
      skippedImages += nodes.length - htmlImages.length;
      // When both formats contain the same set of images, keep the author's Markdown and
      // fill unavailable references with the image we obtained from the rich clipboard.
      if (markdown.length && markdown.length === nodes.length && markdown.length === resolved.length) {
        skippedImages = 0;
        for (var j = markdown.length - 1; j >= 0; j--) {
          var entry = markdown[j], item = resolved[j];
          if (item.skipped && accessible(entry.href)) continue;
          if (item.skipped) skippedImages++;
          var alt = entry.alt || htmlImages[j].alt;
          text = text.slice(0, entry.start) + (item.url ? link(alt, item.url, true) : alt) + text.slice(entry.end);
        }
      } else {
        var rich = renderHtml(fragment, rendered, 0).trim();
        text = rich || plain;
      }
    } else if (markdown.length) {
      var filesForMarkdown = selectFiles(markdown, files);
      for (var k = markdown.length - 1; k >= 0; k--) {
        var image = markdown[k], file = filesForMarkdown[k];
        if (accessible(image.href) && !file) continue;
        var replacement = await imageMarkdown(image, file, budget);
        if (replacement.skipped) skippedImages++;
        text = text.slice(0, image.start) + replacement.text + text.slice(image.end);
      }
    } else if (files.length) {
      var additions = [];
      for (var a = 0; a < Math.min(files.length, MAX_IMAGES); a++) {
        var insertion = await imageMarkdown({ href: '', alt: inlineText(files[a].name || '') }, files[a], budget);
        if (insertion.skipped) skippedImages++;
        else additions.push(insertion.text);
      }
      skippedImages += Math.max(0, files.length - MAX_IMAGES);
      if (additions.length) text = [text.trimEnd()].concat(additions).filter(Boolean).join('\n\n');
    }
    return { text: text, skippedImages: skippedImages };
  }

  function readMarkdown(transfer) {
    if (!transfer) return null;
    var plain = get(transfer, 'text/plain').replace(/\r\n?/g, '\n'), html = get(transfer, 'text/html');
    var files = imageFiles(transfer), markdown = markdownImages(plain), fragment, nodes = [];
    if (html.length <= MAX_HTML && /<(?:img|svg)(?:\s|>)/i.test(html)) {
      // Template contents are inert, including images and nested frames.
      var template = document.createElement('template');
      template.innerHTML = html;
      fragment = template.content;
      nodes = Array.from(fragment.querySelectorAll('img, svg')).filter(function (node) {
        return !node.parentElement || !node.parentElement.closest('script, style, svg, object, iframe');
      });
    }
    var unavailable = markdown.some(function (image) { return !accessible(image.href); });
    var richBytes = nodes.some(function (node) { return node.localName === 'svg' || /^(?:data|blob):/i.test((node.getAttribute('src') || '').trim()); });
    if (!files.length && !unavailable && (!nodes.length || markdown.length === nodes.length && !richBytes)) return null;
    return paste(plain, markdown, files, fragment, nodes).catch(function () {
      return { text: plain, skippedImages: nodes.length || markdown.length || files.length };
    });
  }

  RV.Clipboard = { readMarkdown: readMarkdown };
}());
