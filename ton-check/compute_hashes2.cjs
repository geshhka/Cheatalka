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
  
  const { storeWalletIdV5R1 } = require('@ton/ton/dist/wallets/v5r1/WalletV5R1WalletId');
  const code = cells[0];
  const testPubKey = Buffer.from('0101010101010101010101010101010101010101010101010101010101010101', 'hex');
  
  // Test 1: mainnet, wc 0, subwallet 0
  const data1 = beginCell()
    .storeUint(1, 1)
    .storeUint(0, 32)
    .store(require('@ton/ton/dist/wallets/v5r1/WalletV5R1WalletId').storeWalletIdV5R1({ networkGlobalId: -239, context: { workchain: 0, walletVersion: 'v5r1', subwalletNumber: 0 } }))
    .storeBuffer(Buffer.from('0101010101010101010101010101010101010101010101010101010101010101', 'hex'), 32)
    .storeBit(0)
    .endCell();
  const addr1 = contractAddress(0, { code: cells[0], data: data1 });
  console.log('mainnet wc0 sub0:', addr1.toString());
  console.log('Data cell 1 hash:', data1.hash().toString('hex'));
  const stateInit1 = beginCell().storeUint(0x30, 5).storeRef(cells[0]).storeRef(data1).endCell();
  console.log('State init 1 hash:', stateInit1.hash().toString('hex'));
  
  // Test 2: testnet, wc 0, subwallet 0
  const data2 = beginCell()
    .storeUint(1, 1)
    .storeUint(0, 32)
    .store(require('@ton/ton/dist/wallets/v5r1/WalletV5R1WalletId').storeWalletIdV5R1({ networkGlobalId: -3, context: { workchain: 0, walletVersion: 'v5r1', subwalletNumber: 0 } }))
    .storeBuffer(Buffer.from('0101010101010101010101010101010101010101010101010101010101010101', 'hex'), 32)
    .storeBit(0)
    .endCell();
  const addr2 = contractAddress(0, { code: cells[0], data: data2 });
  console.log('testnet wc0 sub0:', addr2.toString());
  console.log('Data cell 2 hash:', data2.hash().toString('hex'));
  const stateInit2 = beginCell().storeUint(0x30, 5).storeRef(cells[0]).storeRef(data2).endCell();
  console.log('State init 2 hash:', stateInit2.hash().toString('hex'));
  
  // Test 3: mainnet, wc -1, subwallet 0
  const data3 = beginCell()
    .storeUint(1, 1)
    .storeUint(0, 32)
    .store(require('@ton/ton/dist/wallets/v5r1/WalletV5R1WalletId').storeWalletIdV5R1({ networkGlobalId: -239, context: { workchain: -1, walletVersion: 'v5r1', subwalletNumber: 0 } }))
    .storeBuffer(Buffer.from('0101010101010101010101010101010101010101010101010101010101010101', 'hex'), 32)
    .storeBit(0)
    .endCell();
  const addr3 = contractAddress(-1, { code: cells[0], data: data3 });
  console.log('mainnet wc-1 sub0:', addr3.toString());
  console.log('Data cell 3 hash:', data3.hash().toString('hex'));
  const stateInit3 = beginCell().storeUint(0x30, 5).storeRef(cells[0]).storeRef(data3).endCell();
  console.log('State init 3 hash:', stateInit3.hash().toString('hex'));
  
  // Test 4: mainnet, subwallet 42
  const data4 = beginCell()
    .storeUint(1, 1)
    .storeUint(0, 32)
    .store(require('@ton/ton/dist/wallets/v5r1/WalletV5R1WalletId').storeWalletIdV5R1({ networkGlobalId: -239, context: { workchain: 0, walletVersion: 'v5r1', subwalletNumber: 42 } }))
    .storeBuffer(Buffer.from('0101010101010101010101010101010101010101010101010101010101010101', 'hex'), 32)
    .storeBit(0)
    .endCell();
  const addr4 = contractAddress(0, { code: cells[0], data: data4 });
  console.log('mainnet wc0 sub42:', addr4.toString());
  console.log('Data cell 4 hash:', data4.hash().toString('hex'));
  const stateInit4 = beginCell().storeUint(0x30, 5).storeRef(cells[0]).storeRef(data4).endCell();
  console.log('State init 4 hash:', stateInit4.hash().toString('hex'));
  
} catch (e) {
  console.error('Error:', e.message);
  console.error(e.stack);
}