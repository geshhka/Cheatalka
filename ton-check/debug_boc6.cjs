const fs = require('fs');
const path = require('path');
const { Cell } = require('@ton/core');

const sourcePath = path.join(__dirname, 'node_modules', '@ton', 'ton', 'dist', 'wallets', 'v5r1', 'WalletContractV5R1.js');
const sourceFile = fs.readFileSync(sourcePath, 'utf8');

const match = sourceFile.match(/Buffer\.from\('([^']+)'/);
if (!match) {
  console.error('BOC hex not found in source');
  process.exit(1);
}

const bocHex = match[1];
console.log('BOC hex length:', bocHex.length);

try {
  const cells = Cell.fromBoc(Buffer.from(bocHex, 'hex'));
  console.log('Number of cells:', cells.length);
  const root = cells[0];
  console.log('Root cell hash:', root.hash().toString('hex'));
  console.log('Root cell depth:', root.depth());
  console.log('Root cell bits:', root.bitsLen());
  console.log('Root cell refs:', root.refs.length);
  
  // Also compute the state init hash for a test address
  const { beginCell, contractAddress, SendMode } = require('@ton/core');
  const testPubKey = Buffer.alloc(32, 1); // dummy pubkey
  const walletId = {
    networkGlobalId: -239,
    context: { workchain: 0, walletVersion: 'v5r1', subwalletNumber: 0 }
  };
  const { storeWalletIdV5R1 } = require('@ton/ton/dist/wallets/v5r1/WalletV5R1WalletId');
  const data = beginCell()
    .storeUint(1, 1)
    .storeUint(0, 32)
    .store(storeWalletIdV5R1(walletId))
    .storeBuffer(testPubKey, 32)
    .storeBit(0)
    .endCell();
  
  const code = cells[0];
  const addr = contractAddress(0, { code, data });
  console.log('Test address:', addr.toString());
  
} catch (e) {
  console.error('Error:', e.message);
  console.error(e.stack);
  
  const bocBuffer = Buffer.from(bocHex, 'hex');
  console.log('BOC buffer length:', bocBuffer.length);
  console.log('First 4 bytes (magic):', bocBuffer.subarray(0, 4).toString('hex'));
  console.log('Flags byte:', bocBuffer[4].toString(16));
  console.log('Size (bytes 5-6):', bocBuffer.readUInt16BE(5));
  console.log('Offset (bytes 7-8):', bocBuffer.readUInt16BE(7));
  console.log('Last 4 bytes (CRC32C):', bocBuffer.subarray(bocBuffer.length - 4).toString('hex'));
}