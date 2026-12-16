import { Cell, beginCell, external, Address, storeMessage } from '@ton/core';
import { WalletContractV5R1 } from '@ton/ton';

// args: walletRaw pubkeyHex signedBodyBocHex withInit(0/1)
const [walletRaw, pubkeyHex, signedBodyHex, withInitS] = process.argv.slice(2);
const signedBody = Cell.fromBoc(Buffer.from(signedBodyHex, 'hex'))[0];
let init = undefined;
if (withInitS === '1') {
  const w = WalletContractV5R1.create({
    publicKey: Buffer.from(pubkeyHex, 'hex'),
    walletId: { networkGlobalId: -3, context: { workchain: 0, walletVersion: 'v5r1', subwalletNumber: 0 } },
  });
  init = w.init;
}
const msg = external({ to: Address.parse(walletRaw), init, body: signedBody });
const msgCell = beginCell().store(storeMessage(msg)).endCell();
console.log(JSON.stringify({ boc_hex: msgCell.toBoc().toString('hex'), hash: msgCell.hash().toString('hex') }));
