// Rebuild with mathjax-full@3.2.2 and esbuild@0.25.12:
// esbuild entry.js --bundle --minify --platform=neutral --outfile=tex-svg.js
const {mathjax} = require('mathjax-full/js/mathjax.js');
const {TeX} = require('mathjax-full/js/input/tex.js');
const {SVG} = require('mathjax-full/js/output/svg.js');
const {liteAdaptor} = require('mathjax-full/js/adaptors/liteAdaptor.js');
const {RegisterHTMLHandler} = require('mathjax-full/js/handlers/html.js');
require('mathjax-full/js/input/tex/ams/AmsConfiguration.js');
const adaptor = liteAdaptor();
RegisterHTMLHandler(adaptor);
const output = new SVG({fontCache:'none'});
globalThis.renderTex = (tex, display) => {
    // Separate TeX state per equation. No autoload, HTML or file extensions.
    const input = new TeX({packages:['base','ams'],maxBuffer:8192,maxMacros:500,
        formatError:(_,err)=>{throw Error(err.message)}});
    const doc = mathjax.document('', {InputJax:input,OutputJax:output});
    const node = doc.convert(tex, {display});
    return adaptor.innerHTML(node);
};
