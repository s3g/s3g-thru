// Printable-ASCII advance widths measured from Schwung's device font atlas:
// https://github.com/charlesvestal/schwung/blob/main/tools/param-pages/font5x7.json
// Includes the one-pixel character spacing.
const advances = [
    6, 2, 4, 6, 6, 6, 6, 3, 4, 4, 6, 6, 3, 6, 3, 6,
    6, 4, 6, 6, 6, 6, 6, 6, 6, 6, 3, 3, 5, 6, 5, 6,
    6, 6, 6, 6, 6, 6, 6, 6, 6, 4, 6, 6, 6, 6, 6, 6,
    6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 4, 6, 4, 6, 6,
    4, 6, 6, 5, 6, 6, 6, 6, 6, 4, 5, 5, 4, 6, 6, 6,
    6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 4, 2, 4, 6,
];

export function oledTextWidth(value) {
    let width=0;
    for(const char of String(value))width+=advances[char.charCodeAt(0)-32]??6;
    return width;
}
