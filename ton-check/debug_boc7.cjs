const fs = require('fs');
const path = require('path');
const { Cell, beginCell, contractAddress, SendMode } = require('@ton/core');

const sourcePath = path.join(__dirname, 'node_modules', '@ton', 'ton', 'dist', 'wallets', 'v5r1', 'WalletContractV5R1.js');
const sourceFile = fs.readFileSync(sourcePath, 'utf8');

const match = sourceFile.match(/Buffer\.from\('([^']+)'/);
if (!match) {
  console.error('BOC hex not found in source');
  process.exit(1);
}

const bocHex = match[1];

try {
  const cells = Cell.fromBoc(Buffer.from(bocHex, 'hex'));
  const root = cells[0];
  console.log('Root cell hash:', root.hash().toString('hex'));
  console.log('Root cell depth:', root.depth());
  console.log('Root cell bits:', root.bitsLen());
  console.log('Root cell refs:', root.refs.length);
  
  // Compute test address
  const { storeWalletIdV5R1 } = require('@ton/ton/dist/wallets/v5r1/WalletV5R1WalletId');
  const code = cells[0];
  const testPubKey = Buffer.alloc(32, 1);
  const walletId = {
    networkGlobalId: -239,
    context: { workchain: 0, walletVersion: 'v5r1', subwalletNumber: 0 }
  };
  const data = beginCell()
    .storeUint(1, 1)
    .storeUint(0, 32)
    .store(storeWalletIdV5R1(walletId))
    .storeBuffer(testPubKey, 32)
    .storeBit(0)
    .endCell();
  
  const addr = contractAddress(0, { code: cells[0], data });
  console.log('Test address (mainnet):', addr.toString());
  
  // Test with testnet
  const walletIdTestnet = {
    networkGlobalId: -3,
    context: { workchain: 0, walletVersion: 'v5r1', subwalletNumber: 0 }
  };
  const dataTestnet = beginCell()
    .storeUint(1, 1)
    .storeUint(0, 32)
    .store(storeWalletIdV5R1(walletIdTestnet))
    .storeBuffer(testPubKey, 32)
    .storeBit(0)
    .endCell();
  
  const addrTestnet = contractAddress(0, { code: cells[0], data: dataTestnet });
  console.log('Test address (testnet):', addrTestnet.toString());
  
} catch (e) {
  console.error('Error:', e.message);
  console.error(e.stack);
}