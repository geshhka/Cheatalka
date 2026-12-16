const { Address } = require('@ton/core');

const cases = [
  ['mainnet wc0 sub0', 0, '34e353fe68e7874cf5a8124af5cba7540cd306169f4ad4039151e318174a76c9'],
  ['testnet wc0 sub0', 0, 'debd442a01d7562dfa3f37c44d9d420e39aa2ef4f9f7a402ed1e3b9c0e389287'],
  ['mainnet wc-1 sub0', -1, 'a4abc42a8e541af5f3c0590f99000ae86842ba0a0355d57592301f9e6abbac2f'],
  ['mainnet wc0 sub42', 0, 'e006b40ad337f513b6f8fb9cdc64575fef5b3e3dbef08b82848b776595027e9b'],
];

for (const [name, wc, hashHex] of cases) {
  const a = new Address(wc, Buffer.from(hashHex, 'hex'));
  console.log(name);
  console.log('  bounce=true :', a.toString({ bounceable: true, testnet: (name.startsWith('testnet')) }));
  console.log('  bounce=false:', a.toString({ bounceable: false, testnet: (name.startsWith('testnet')) }));
}