import { beginCell, internal, Address } from '@ton/core';
import { storeOutList } from '@ton/core/dist/types/OutList.js';
import { storeWalletIdV5R1 } from '@ton/ton/dist/wallets/v5r1/WalletV5R1WalletId.js';

// args: destRaw amountNano comment seqno [jetton] [bounce] [networkGlobalId]
const [destRaw, amountNano, comment, seqnoS, jettonS, bounceS, netS] = process.argv.slice(2);
const seqno = Number(seqnoS || '0');
// networkGlobalId must match the firmware the BoC is signed for (-3 testnet,
// -239 mainnet); the host client passes the id reported by GET_ADDRESS.
const wid = { networkGlobalId: netS ? Number(netS) : -3, context: { workchain: 0, walletVersion: 'v5r1', subwalletNumber: 0 } };
const outMsg = internal({
  to: Address.parse(destRaw),
  value: BigInt(amountNano),
  bounce: bounceS === '1',  // host decides by recipient state (uninitialized -> false by default)
  body: jettonS === '1'
    ? beginCell().storeUint(0x73622d, 32).storeUint(0, 64).storeAddress(Address.parse(destRaw)).endCell()
    : (comment ? beginCell().storeUint(0, 32).storeStringTail(comment).endCell() : undefined),
});
const packed = beginCell().store(storeOutList([{ type: 'sendMsg', mode: 3, outMsg }])).endCell();
const signing = beginCell()
  .storeUint(0x7369676e, 32)
  .store(storeWalletIdV5R1(wid))
  .storeUint(seqno === 0 ? 0xffffffff : Math.floor(Date.now() / 1000) + 600, 32)
  .storeUint(seqno, 32)
  .storeMaybeRef(packed)
  .storeUint(0, 1)
  .endCell();
console.log(JSON.stringify({ boc_hex: signing.toBoc().toString('hex'), hash: signing.hash().toString('hex') }));
