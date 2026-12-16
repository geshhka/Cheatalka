import fs from 'fs';
import { mnemonicToPrivateKey } from '@ton/crypto';
import { WalletContractV5R1 } from '@ton/ton';

const log = fs.readFileSync('tmp-serial.log', 'utf-8');
const m = log.match(/\[wallet-debug-seed\]\s+(.+?)\s+\[WARNING:/);
const words = m[1].trim().split(/\s+/);
const kp = await mnemonicToPrivateKey(words);
for (const net of [-239, -3]) {
  const w = WalletContractV5R1.create({
    publicKey: kp.publicKey,
    walletId: { networkGlobalId: net, context: { workchain: 0, walletVersion: 'v5r1', subwalletNumber: 0 } },
  });
  console.log(net, w.address.toRawString().toLowerCase());
}
console.log('expected ca9d402f4abc7700fee8644892e3b939b6002b4a7db3a5e65c0a0230ce14758c');