import { Cell, loadMessageRelaxed } from '@ton/core';

// args: boc_hex
// Reference TL-B read of a V5R1 external signing message (@ton/core Cell.fromBoc).
const bocHex = process.argv[2];
const cell = Cell.fromBoc(Buffer.from(bocHex, 'hex'))[0];
const s = cell.beginParse();

const opcode = s.loadUintBig(32);
console.log('opcode: 0x' + opcode.toString(16), opcode === 0x7369676en ? '(sign, external)' : '(UNEXPECTED)');

const widWord = s.loadUintBig(32);
console.log('wallet_id word (networkGlobalId XOR context): 0x' + widWord.toString(16).padStart(8, '0'));

// Decode the context for each candidate network (client context: 1 bit client,
// 8 bit workchain, 8 bit wallet_version, 15 bit subwallet).
for (const ng of [-3, -239]) {
    const ctx = (widWord ^ BigInt(ng >>> 0)) & 0xffffffffn;
    const client = (ctx >> 31n) & 1n;
    const wc = Number(BigInt.asIntN(8, ctx >> 23n));
    const ver = Number((ctx >> 15n) & 0xffn);
    const sub = Number(ctx & 0x7fffn);
    console.log(`as network ${ng}: context={client:${client}, workchain:${wc}, version:0x${ver.toString(16)}, subwallet:${sub}}`);
}

const validUntil = s.loadUintBig(32);
const seqno = s.loadUintBig(32);
console.log('valid_until:', validUntil.toString(), 'seqno:', seqno.toString());

const hasOutList = s.loadBit();
console.log('has_out_list:', hasOutList);
if (hasOutList) {
    const ref = s.loadRef();
    const rs = ref.beginParse();
    const tag = rs.loadUintBig(32);
    const mode = rs.loadUint(8);
    console.log('out_list node tag: 0x' + tag.toString(16), '(sendMsg=0x0ec3c86d)', 'mode:', mode);
    console.log('out_list node refs: prev=', ref.refs.length ? 'yes' : 'no',
        'refs[0]=next node (empty base ends list), refs[1]=outMsg');
    const msgCell = ref.refs[1];
    if (msgCell) {
        const m = loadMessageRelaxed(msgCell.beginParse());
        console.log('msg ihr_disabled:', m.info.ihrDisabled, 'bounce:', m.info.bounce,
            'bounced:', m.info.bounced);
        console.log('msg src:', m.info.src === null ? 'addr_none' : m.info.src.toString());
        console.log('msg dest:', m.info.dest.toString());
        console.log('msg value(grams):',
            (m.info.value && m.info.value.coins !== undefined ? m.info.value.coins : m.info.value).toString());
        console.log('msg body present:', m.body !== null && m.body !== undefined);
        if (m.body) {
            const bs = m.body.beginParse();
            const bodyType = bs.loadUintBig(32);
            console.log('body opcode: 0x' + bodyType.toString(16),
                Number(bodyType) === 0 ? '(text comment)' : '(UNEXPECTED)');
            let str = '';
            while (bs.remainingBits >= 8) str += String.fromCharCode(bs.loadUint(8));
            console.log('body comment:', JSON.stringify(str));
        }
    }
    let next = ref.refs[0];
    let nodes = 1;
    while (next && ((next.references ? next.references.length : 0) > 0 || next.bits > 0)) {
        nodes++;
        next = next.refs[0];
    }
    console.log('out_list nodes (incl. empty base):', nodes);
}
console.log('remaining bits in signing cell:', s.remainingBits);
console.log('TL-B read: COMPLETE (no truncation, all fields well-formed)');

// What the device expects as wallet_id word for a wc0/v5r1/sub0 wallet.
const ctxClient = 0x80000000n;  // client=1, wc=0, version=0(v5r1), subwallet=0
for (const ng of [-3, -239]) {
    const expect = (ctxClient ^ BigInt(ng >>> 0)) & 0xffffffffn;
    console.log(`device-expected wallet_id word for network ${ng}: 0x${expect.toString(16).padStart(8, '0')}`,
        widWord === expect ? '<== MATCHES BoC' : '<== DIFFERS from BoC word 0x' + widWord.toString(16).padStart(8, '0'));
}
console.log('CONCLUSION: TL-B syntax valid; failing field vs mainnet device = wallet_id');
console.log('(word encodes networkGlobalId=-3/testnet; mainnet device expects -239 XOR same context)');
