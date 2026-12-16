import fs from 'fs';
import { mnemonicToPrivateKey } from '@ton/crypto';
import { WalletContractV5R1 } from '@ton/ton';

function extractWords(log) {
  const m = log.match(/\[wallet-debug-seed\]\s+(.+?)\s+\[WARNING:/);
  if (!m) throw new Error('wallet-debug-seed line not found');
  const words = m[1].trim().split(/\s+/);
  if (words.length !== 24) throw new Error('invalid mnemonic word count');
  return words.join(' ');
}

function extractAddressRaw(log) {
  const m = log.match(/\[wallet-gen\].*address_raw=(0:[0-9a-fA-F]{64})/);
  if (!m) throw new Error('wallet-gen address_raw not found');
  return m[1].toLowerCase();
}

async function main() {
  const args = process.argv.slice(2);
  const deleteFlag = args.includes('--delete');
  const logPath = args.find(a => !a.startsWith('-'));
  if (!logPath) {
    console.error('Usage: node check.js <logfile> [--delete]');
    process.exit(1);
  }

  try {
    const log = fs.readFileSync(logPath, 'utf-8');
    let mnemonic, expectedRaw;
    try {
      mnemonic = extractWords(log);
      expectedRaw = extractAddressRaw(log);
    } catch (e) {
      console.error('FAIL');
      process.exitCode = 1;
      return;
    }

    let computedRaw;
    try {
      const keyPair = await mnemonicToPrivateKey(mnemonic.split(' '));
      const wallet = WalletContractV5R1.create({
        publicKey: keyPair.publicKey,
        walletId: {
          networkGlobalId: -3,
          context: { workchain: 0, walletVersion: 'v5r1', subwalletNumber: 0 },
        },
      });
      computedRaw = wallet.address.toRawString().toLowerCase();
    } catch (e) {
      console.error('FAIL');
      process.exitCode = 1;
      return;
    }

    const pass = computedRaw === expectedRaw;
    console.log(pass ? 'PASS' : 'FAIL');
    console.log(computedRaw);
    if (!pass) process.exitCode = 1;
  } catch (e) {
    console.error('FAIL');
    process.exitCode = 1;
  } finally {
    if (deleteFlag) {
      try { fs.unlinkSync(logPath); } catch (_) {}
    }
  }
}

main().catch(() => {
  console.error('FAIL');
  process.exitCode = 1;
});