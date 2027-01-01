// SPDX-License-Identifier: GPL-3.0-only
// QR code minimal : octets, correction M, versions 1 à 6 (106 caractères). Renvoie une image PNG.
function qrCode(text) {
  // Par version : octets de données, octets de correction par bloc, nombre de blocs
  const SIZES = [null, [16, 10, 1], [28, 16, 1], [44, 26, 1], [64, 18, 2], [86, 24, 2], [108, 16, 4]];
  const bytes = new TextEncoder().encode(text);
  const version = SIZES.findIndex((s) => s && s[0] - 2 >= bytes.length);
  if (version < 1) return '';
  const [total, ecc, blocks] = SIZES[version];
  const size = 17 + 4 * version;

  // Données : mode octet, longueur, contenu, remplissage
  const bits = [];
  const add = (value, count) => {
    for (let i = count - 1; i >= 0; i--) bits.push((value >> i) & 1);
  };
  add(4, 4);
  add(bytes.length, 8);
  bytes.forEach((b) => add(b, 8));
  add(0, Math.min(4, total * 8 - bits.length));
  while (bits.length % 8) bits.push(0);
  const data = [];
  for (let i = 0; i < bits.length; i += 8) data.push(parseInt(bits.slice(i, i + 8).join(''), 2));
  for (let pad = 0xec; data.length < total; pad ^= 0xec ^ 0x11) data.push(pad);

  // Correction d'erreurs Reed-Solomon dans GF(256)
  const multiply = (a, b) => {
    let r = 0;
    for (; b; b >>= 1) {
      if (b & 1) r ^= a;
      a = (a << 1) ^ (a & 128 ? 0x11d : 0);
    }
    return r;
  };
  let generator = [1];
  for (let i = 0, root = 1; i < ecc; i++, root = multiply(root, 2)) {
    const next = [...generator, 0];
    generator.forEach((c, k) => (next[k + 1] ^= multiply(c, root)));
    generator = next;
  }
  const length = total / blocks;
  const parts = Array.from({ length: blocks }, (_, b) => {
    const block = data.slice(b * length, (b + 1) * length);
    const rest = [...block, ...Array(ecc).fill(0)];
    for (let i = 0; i < length; i++) {
      const factor = rest[i];
      generator.forEach((c, k) => (rest[i + k] ^= multiply(c, factor)));
    }
    return { block, check: rest.slice(length) };
  });
  const words = [];
  for (let i = 0; i < length; i++) parts.forEach((p) => words.push(p.block[i]));
  for (let i = 0; i < ecc; i++) parts.forEach((p) => words.push(p.check[i]));

  // Motifs fixes
  const grid = Array.from({ length: size }, () => Array(size).fill(null));
  const square = (row, col, radius, dark) => {
    for (let r = -radius; r <= radius; r++)
      for (let c = -radius; c <= radius; c++)
        if (grid[row + r] && col + c >= 0 && col + c < size)
          grid[row + r][col + c] = dark(Math.max(Math.abs(r), Math.abs(c)));
  };
  for (const [r, c] of [
    [3, 3],
    [3, size - 4],
    [size - 4, 3],
  ])
    square(r, c, 4, (d) => +(d !== 2 && d !== 4));
  if (version > 1) square(size - 7, size - 7, 2, (d) => +(d !== 1));
  for (let i = 8; i < size - 8; i++) grid[6][i] = grid[i][6] = +!(i % 2);

  // Format : correction M, masque 0, toujours les mêmes 15 bits
  const format = 0b101010000010010;
  for (let i = 0; i < 15; i++) {
    const bit = (format >> i) & 1;
    grid[i < 6 ? i : i < 8 ? i + 1 : size - 15 + i][8] = bit;
    grid[8][i < 8 ? size - 1 - i : i < 9 ? 7 : 14 - i] = bit;
  }
  grid[size - 8][8] = 1;

  // Données en zigzag, deux colonnes à la fois
  let index = 0;
  for (let right = size - 1, up = true; right > 0; right -= 2, up = !up) {
    if (right === 6) right--;
    for (let k = 0; k < size; k++) {
      const row = up ? size - 1 - k : k;
      for (const col of [right, right - 1]) {
        if (grid[row][col] !== null) continue;
        const bit = index < words.length * 8 ? (words[index >> 3] >> (7 - (index & 7))) & 1 : 0;
        index++;
        grid[row][col] = bit ^ +!((row + col) % 2);
      }
    }
  }

  const scale = 8;
  const canvas = document.createElement('canvas');
  canvas.width = canvas.height = size * scale;
  const pen = canvas.getContext('2d');
  pen.fillStyle = '#fff';
  pen.fillRect(0, 0, canvas.width, canvas.height);
  pen.fillStyle = '#000';
  grid.forEach((line, r) =>
    line.forEach((dark, c) => dark && pen.fillRect(c * scale, r * scale, scale, scale)),
  );
  return canvas.toDataURL();
}
