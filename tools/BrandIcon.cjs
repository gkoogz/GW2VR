// Compile the wordmark to the Windows setup resource. Node + sharp are
// needed only to regenerate the icon, never to build or run GW2VR.
const fs = require('node:fs');
const path = require('node:path');
const sharp = require('sharp');
const root = path.join(__dirname, '..');
const art = fs.readFileSync(path.join(root, 'assets/brand/GW2VR.svg'), 'utf8');
const glyphs = [...art.matchAll(/<path [^>]+\/>/g)].map(m => m[0]);
const colors = [...art.matchAll(/fill="(#[\da-f]{6})"/gi)].map(m => m[1]);
if (glyphs.length !== 5 || colors.length !== 2 || !art.includes('skewX(-10)'))
    throw new Error('Review the icon crop for the changed wordmark.');
const sizes = [16, 20, 24, 32, 40, 48, 64, 96, 128, 256];

async function render(pixels) {
    const stacked = pixels >= 48;
    const game = stacked ? '<g fill="' + colors[0] +
        '" transform="translate(35 46) scale(.57) skewX(-10)">' +
        glyphs.slice(0, 3).join('') + '</g>' : '';
    const svg = '<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 256 256" width="1024" height="1024">' +
        '<rect x="5" y="5" width="246" height="246" rx="53" fill="#0f1b27" stroke="#4b7587" stroke-width="5"/>' +
        game + '<g fill="' + colors[1] + '" transform="translate(31 ' + (stacked ? 114 : 80) +
        ') scale(.96) skewX(-10) translate(-343 0)">' + glyphs.slice(3).join('') + '</g></svg>';
    return sharp(Buffer.from(svg)).resize(pixels, pixels).png().toBuffer();
}

async function build() {
    const images = await Promise.all(sizes.map(render));
    const table = Buffer.alloc(6 + 16 * sizes.length);
    table.writeUInt16LE(1, 2);
    table.writeUInt16LE(sizes.length, 4);
    let offset = table.length;
    images.forEach((image, i) => {
        const at = 6 + 16 * i;
        table[at] = table[at + 1] = sizes[i] % 256;
        table.writeUInt16LE(1, at + 4);
        table.writeUInt16LE(32, at + 6);
        table.writeUInt32LE(image.length, at + 8);
        table.writeUInt32LE(offset, at + 12);
        offset += image.length;
    });
    const file = path.join(root, 'installer/setup.ico');
    const bytes = Buffer.concat([table, ...images]);
    if (process.argv.includes('--check')) {
        if (!fs.readFileSync(file).equals(bytes)) throw new Error('Rebuild with tools/BrandIcon.cjs');
    } else fs.writeFileSync(file, bytes);
}
build().catch(error => { console.error(error); process.exitCode = 1; });
