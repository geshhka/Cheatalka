const { mnemonicToPrivateKey } = require('@ton/crypto');
const { WalletContractV5R1, internal, SendMode, beginCell, Address } = require('@ton/ton');
const { Cell } = require('@ton/core');

const MNEMONIC = 'hospital stove relief fringe tongue always charge angry urge sentence again match nerve inquiry senior coconut label tumble carry category beauty bean road solution';
const DEST_HEX = 'cdac97c9162b2e141ad4463828b2a70efdf8762b97e83563f352becf902e88a6';

function carr(name, buf) {
  const parts = [];
  for (let i = 0; i < buf.length; i += 16) {
    parts.push(Array.from(buf.subarray(i, i + 16)).map(b => '0x' + b.toString(16).padStart(2, '0')).join(', '));
  }
  return `static const uint8_t ${name}[] = {${parts.join(',\n')}};`;
}

async function main() {
  const kp = await mnemonicToPrivateKey(MNEMONIC.split(' '));
  console.log('// fixture pubkey:', kp.publicKey.toString('hex'));
  const wallet = WalletContractV5R1.create({
    publicKey: kp.publicKey,
    walletId: { networkGlobalId: -3, context: { workchain: 0, walletVersion: 'v5r1', subwalletNumber: 0 } },
  });
  console.log('// wallet raw:', wallet.address.toRawString());
  const msg = internal({
    to: Address.parse('0:' + DEST_HEX),
    value: 1500000000n,
    bounce: true,
    body: beginCell().storeUint(0, 32).storeStringTail('Stage5 fixture payment').endCell(),
  });
  const transfer = wallet.createTransfer({
    seqno: 0,
    secretKey: kp.secretKey,
    messages: [msg],
    sendMode: SendMode.PAY_GAS_SEPARATELY,
  });
  const body = transfer;  // createTransfer returns the signed body cell itself
  console.log('// transfer bits:', transfer.bits.length, 'refs:', transfer.refs.length, 'body bits:', body.bits.length, 'body refs:', body.refs.length);
  const sigLenBits = 512;
  const slice = body.beginParse();
  const signingBits = slice.loadBits(body.bits.length - sigLenBits);
  const sig = slice.loadBuffer(64);
  const sb = beginCell().storeBits(signingBits);
  for (const r of body.refs) sb.storeRef(r);
  const signingCell = sb.endCell();
  const signingBoc = signingCell.toBoc();
  console.log(carr('kV5FixtureSigningBoc', signingBoc));
  console.log(carr('kV5FixtureSignature', sig));
  console.log(carr('kV5FixtureSigningHashArr', signingCell.hash()));
  console.log(carr('kV5FixtureSignedBodyHashArr', body.hash()));
  console.log('// wallet_id:', wallet.walletId.networkGlobalId, JSON.stringify(wallet.walletId.context));
  console.log('// seqno in transfer header per createTransfer: 0');
  // wallet_id int32 value
  const { storeWalletIdV5R1 } = require('@ton/ton/dist/wallets/v5r1/WalletV5R1WalletId');
  const c = beginCell().store(storeWalletIdV5R1(wallet.walletId)).endCell();
  const v = c.beginParse().loadInt(32);
  console.log('// wallet_id int32:', v, 'uint32:', v >>> 0);
}

main().catch(e => { console.error(e); process.exit(1); });