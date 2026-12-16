import { Cell, beginCell } from '@ton/core';

// args: signingBocHex sigHex -> tail-packed signed body (message || signature)
const [bocHex, sigHex] = process.argv.slice(2);
const signing = Cell.fromBoc(Buffer.from(bocHex, 'hex'))[0];
const signed = beginCell()
  .storeSlice(signing.beginParse())
  .storeBuffer(Buffer.from(sigHex, 'hex'))
  .endCell();
console.log(JSON.stringify({ boc_hex: signed.toBoc().toString('hex'), hash: signed.hash().toString('hex') }));
