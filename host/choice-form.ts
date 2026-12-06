// Recognize a *whole* small subset, not fragments of arbitrary HTML. An unrecognized
// token anywhere (including an extra caption, hidden input or disabled option) is a
// reason to leave the entire form on the Mac. Never repair malformed HTML or truncate.
export interface DeviceChoice {
  name: string;
  title: string;
  choices: { value: string; label: string; display: string }[];
}

function plain(raw: string): string | undefined {
  const entities: Record<string, string> = { '&amp;': '&', '&lt;': '<', '&gt;': '>', '&quot;': '"', '&apos;': "'" };
  // Don't guess how a particular HTML renderer decodes references we don't support.
  if (/&(?!(?:amp|lt|gt|quot|apos);)[a-z#\d]/i.test(raw)) return;
  const text = raw.replace(/&(?:amp|lt|gt|quot|apos);/g, m => entities[m]!).replace(/[\t\r\n ]+/g, ' ').trim();
  if (!text || /[\p{Cc}\p{Cf}\p{Cs}\p{Zl}\p{Zp}]/u.test(text)) return;
  return text;
}

// Only explicit quoted type/name/value and bare checked/selected/required are
// supported. In particular never interpret duplicate attributes, JS, CSS, or ARIA.
function attributes(raw: string, allowed: string[]): Map<string, string> | undefined {
  const attrs = new Map<string, string>();
  const token = /[\t\n\r ]+([a-z]+)(?:[\t\n\r ]*=[\t\n\r ]*(?:"([^"<>]*)"|'([^'<>]*)'))?/iy;
  let pos = 0;
  while (pos < raw.length) {
    token.lastIndex = pos;
    const m = token.exec(raw);
    if (!m) return /^[\t\n\r ]*$/.test(raw.slice(pos)) ? attrs : undefined;
    const key = m[1]!.toLowerCase();
    const value = m[2] ?? m[3];
    if (attrs.has(key) || !allowed.includes(key)) return;
    if ((key === 'type' || key === 'name' || key === 'value') !== (value !== undefined)) return;
    // Values are machine data, not labels: do not normalize/decode them differently from OMP.
    if (value !== undefined && (!value || /[&\p{Cc}\p{Cf}\p{Cs}]/u.test(value))) return;
    attrs.set(key, value ?? '');
    pos = token.lastIndex;
  }
  return attrs;
}

export function simpleChoice(html: unknown): DeviceChoice | undefined {
  if (typeof html !== 'string' || html.length > 8192) return;
  const source = html.trim();
  let pos = 0;
  function take(re: RegExp) {
    re.lastIndex = pos;
    const m = re.exec(source);
    if (m) pos = re.lastIndex;
    return m;
  }
  if (!take(/<form>\s*/iy)) return;
  const fieldset = take(/<fieldset>\s*<legend>([^<>]*)<\/legend>\s*/iy);
  const caption = fieldset ?? take(/<p>([^<>]*)<\/p>\s*/iy);
  const wrapLabel = !caption && take(/<label>([^<>]*)/iy);
  const title = plain((caption || wrapLabel)?.[1] ?? '');
  if (!title || Buffer.byteLength(title) > 160) return;

  const choices: DeviceChoice['choices'] = [];
  const select = take(/<select([^<>]*)>\s*/iy);
  let name: string | undefined;
  let hasDefault = false;
  if (select) {
    name = attributes(select[1]!, ['name', 'required'])?.get('name');
    if (!name) return;
  } else if (wrapLabel) return;

  for (;;) {
    const m = select ? take(/<option([^<>]*)>([^<>]*)<\/option>\s*/iy)
      : take(/<label>\s*<input([^<>]*?)\s*\/?>([^<>]*)<\/label>\s*/iy);
    if (!m) break;
    if (choices.length === 4) return;
    const attrs = attributes(m[1]!, select ? ['value', 'selected'] : ['type', 'name', 'value', 'checked', 'required']);
    if (!attrs) return;
    if (!select) {
      const group = attrs.get('name');
      if (!group || (name && name !== group) || attrs.get('type')?.toLowerCase() !== 'radio') return;
      name = group;
    }
    const label = plain(m[2]!);
    const value = attrs.get('value') ?? (select ? label : undefined);
    if (!label || !value || choices.some(c => c.value === value || c.label === label)) return;
    const marked = attrs.has(select ? 'selected' : 'checked');
    if (marked && hasDefault) return;
    hasDefault ||= marked;
    const display = marked ? `${label} (default)` : label;
    if (Buffer.byteLength(display) > 64 || choices.some(c => c.display === display)) return;
    choices.push({ label, value, display });
  }
  if (select && !take(/<\/select>\s*/iy)) return;
  if (wrapLabel && !take(/<\/label>\s*/iy)) return;
  if (fieldset && !take(/<\/fieldset>\s*/iy)) return;
  if (!take(/<\/form>/iy) || pos !== source.length || choices.length < 2 || !name) return;
  if (!/^[a-zA-Z_][\w.-]*$/.test(name) || name in Object.prototype || name === 'prototype') return;
  return { name, title, choices };
}
