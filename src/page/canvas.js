// canvas.js: LinkeDOM asks a package named "canvas" for a drawing surface; there is none here
export const createCanvas = (width, height) => ({width, height, getContext: () => null, toDataURL: () => 'data:,', toBlob: f => f(null)});
export default {createCanvas};
