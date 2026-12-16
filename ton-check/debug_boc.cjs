const fs = require('fs');
const { Cell } = require('@ton/core');

// Read the BOC hex directly from the source file
const sourceFile = fs.readFileSync(
  'node_modules/@ton/ton/dist/wallets/v5r1/WalletContractV5R1.js',
  'utf8'
);

// Extract the BOC hex from the source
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
  console.log('Root cell hash:', root.hash.toString('hex'));
  console.log('Root cell depth:', root.depth);
  console.log('Root cell bits:', root.bitsLen);
  console.log('Root cell refs:', root.refs.length);
} catch (e) {
  console.error('Error:', e.message);
  
  // Try to parse manually by skipping CRC32C check
  // The BOC format: magic(4) + flags(1) + size(2) + offset(2) + cells + crc32c(4)
  // Let's try to parse without CRC check
  const bocBuffer = Buffer.from(bocHex, 'hex');
  console.log('BOC buffer length:', bocBuffer.length);
  console.log('First 4 bytes (magic):', bocBuffer.subarray(0, 4).toString('hex'));
  console.log('Flags byte:', bocBuffer[4].toString(16));
  console.log('Size (bytes 5-6):', bocBuffer.readUInt16BE(5));
  console.log('Offset (bytes 7-8):', bocBuffer.readUInt16BE(7));
  console.log('Last 4 bytes (CRC32C):', bocBuffer.subarray(bocBuffer.length - 4).toString('hex'));
}