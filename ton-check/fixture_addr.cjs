const { WalletContractV5R1 } = require('@ton/ton');
const pub = Buffer.from('f6c450a16bb1c514e22f1977e390a3025599aa1e7b00068a6aacf2119484c1bd', 'hex');
const w = WalletContractV5R1.create({ publicKey: pub, walletId: { networkGlobalId: -239, context: { workchain: 0, walletVersion: 'v5r1', subwalletNumber: 0 } } });
console.log('bounce=false mainnet:', w.address.toString({ bounceable: false, testnet: false }));
console.log('bounce=true mainnet:', w.address.toString({ bounceable: true, testnet: false }));
console.log('raw:', w.address.toRawString());