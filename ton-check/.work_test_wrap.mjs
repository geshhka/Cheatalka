import { Cell, beginCell, external, Address, storeMessage } from '@ton/core';
import { WalletContractV5R1 } from '@ton/ton';

console.log('external typeof:', typeof external);
const pub = Buffer.from('11'.repeat(32), 'hex');
const w = WalletContractV5R1.create({
  publicKey: pub,
  walletId: { networkGlobalId: -3, context: { workchain: 0, walletVersion: 'v5r1', subwalletNumber: 0 } },
});
console.log('wallet:', w.address.toRawString());
const body = beginCell().storeUint(0x7369676e, 32).endCell();
try {
  const msg = external({ address: w.address, init: w.init, body });
  console.log('external ok:', msg.hash().toString('hex'));
} catch (e) {
  console.error('external failed:', e.message);
}
try {
  const msg2 = external({ to: w.address, init: w.init, body });
  const msgCell = beginCell().store(storeMessage(msg2)).endCell();
  console.log('external(to) cell hash:', msgCell.hash().toString('hex'), 'boc len:', msgCell.toBoc().length);
} catch (e) {
  console.error('external(to) failed:', e.message);
}
