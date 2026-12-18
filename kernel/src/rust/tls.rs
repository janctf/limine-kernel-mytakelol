#![allow(dead_code)]

pub trait Transport {
    fn write_all(&mut self, data: &[u8]) -> bool;
    fn read_some(&mut self, buf: &mut [u8]) -> Option<usize>;
}

// --- SHA-256 ---
const SHA256_K: [u32; 64] = [
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2,
];

#[derive(Clone, Copy)]
struct Sha256 {
    state: [u32; 8],
    count: u64,
    buf: [u8; 64],
    buf_len: usize,
}

impl Sha256 {
    fn new() -> Self {
        Self {
            state: [
                0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19,
            ],
            count: 0,
            buf: [0; 64],
            buf_len: 0,
        }
    }

    fn compress(&mut self, block: &[u8; 64]) {
        let mut w = [0u32; 64];
        for i in 0..16 {
            w[i] = u32::from_be_bytes([
                block[i * 4],
                block[i * 4 + 1],
                block[i * 4 + 2],
                block[i * 4 + 3],
            ]);
        }
        for i in 16..64 {
            let s0 = w[i - 15].rotate_right(7) ^ w[i - 15].rotate_right(18) ^ (w[i - 15] >> 3);
            let s1 = w[i - 2].rotate_right(17) ^ w[i - 2].rotate_right(19) ^ (w[i - 2] >> 10);
            w[i] = w[i - 16].wrapping_add(s0).wrapping_add(w[i - 7]).wrapping_add(s1);
        }
        let [mut a, mut b, mut c, mut d, mut e, mut f, mut g, mut h] = self.state;
        for i in 0..64 {
            let s1 = e.rotate_right(6) ^ e.rotate_right(11) ^ e.rotate_right(25);
            let ch = (e & f) ^ ((!e) & g);
            let temp1 = h.wrapping_add(s1).wrapping_add(ch).wrapping_add(SHA256_K[i]).wrapping_add(w[i]);
            let s0 = a.rotate_right(2) ^ a.rotate_right(13) ^ a.rotate_right(22);
            let maj = (a & b) ^ (a & c) ^ (b & c);
            let temp2 = s0.wrapping_add(maj);
            h = g;
            g = f;
            f = e;
            e = d.wrapping_add(temp1);
            d = c;
            c = b;
            b = a;
            a = temp1.wrapping_add(temp2);
        }
        self.state[0] = self.state[0].wrapping_add(a);
        self.state[1] = self.state[1].wrapping_add(b);
        self.state[2] = self.state[2].wrapping_add(c);
        self.state[3] = self.state[3].wrapping_add(d);
        self.state[4] = self.state[4].wrapping_add(e);
        self.state[5] = self.state[5].wrapping_add(f);
        self.state[6] = self.state[6].wrapping_add(g);
        self.state[7] = self.state[7].wrapping_add(h);
    }

    fn update(&mut self, data: &[u8]) {
        self.count += data.len() as u64;
        let mut i = 0;
        if self.buf_len > 0 {
            let take = (64 - self.buf_len).min(data.len());
            self.buf[self.buf_len..self.buf_len + take].copy_from_slice(&data[..take]);
            self.buf_len += take;
            i += take;
            if self.buf_len == 64 {
                let blk = self.buf;
                self.compress(&blk);
                self.buf_len = 0;
            }
        }
        while i + 64 <= data.len() {
            let mut blk = [0u8; 64];
            blk.copy_from_slice(&data[i..i + 64]);
            self.compress(&blk);
            i += 64;
        }
        if i < data.len() {
            let rem = data.len() - i;
            self.buf[..rem].copy_from_slice(&data[i..]);
            self.buf_len = rem;
        }
    }

    fn finalize(mut self) -> [u8; 32] {
        let bit_len = self.count * 8;
        self.update(&[0x80]);
        while self.buf_len != 56 {
            self.update(&[0]);
        }
        self.update(&bit_len.to_be_bytes());
        let mut out = [0u8; 32];
        for (idx, word) in self.state.iter().enumerate() {
            out[idx * 4..idx * 4 + 4].copy_from_slice(&word.to_be_bytes());
        }
        out
    }
}

fn sha256(data: &[u8]) -> [u8; 32] {
    let mut h = Sha256::new();
    h.update(data);
    h.finalize()
}

fn hmac_sha256(key: &[u8], data: &[u8]) -> [u8; 32] {
    let mut k = [0u8; 64];
    if key.len() > 64 {
        let hashed = sha256(key);
        k[..32].copy_from_slice(&hashed);
    } else {
        k[..key.len()].copy_from_slice(key);
    }
    let mut ipad = [0x36u8; 64];
    let mut opad = [0x5Cu8; 64];
    for i in 0..64 {
        ipad[i] ^= k[i];
        opad[i] ^= k[i];
    }
    let mut inner = Sha256::new();
    inner.update(&ipad);
    inner.update(data);
    let inner_hash = inner.finalize();

    let mut outer = Sha256::new();
    outer.update(&opad);
    outer.update(&inner_hash);
    outer.finalize()
}

fn hkdf_extract(salt: &[u8], ikm: &[u8]) -> [u8; 32] {
    hmac_sha256(salt, ikm)
}

fn hkdf_expand_label(secret: &[u8; 32], label: &[u8], context: &[u8], out: &mut [u8]) {
    let mut info = [0u8; 128];
    let mut idx = 0usize;
    let out_len = out.len() as u16;
    info[idx..idx + 2].copy_from_slice(&out_len.to_be_bytes());
    idx += 2;
    let full_label_len = 6 + label.len();
    info[idx] = full_label_len as u8;
    idx += 1;
    info[idx..idx + 6].copy_from_slice(b"tls13 ");
    idx += 6;
    info[idx..idx + label.len()].copy_from_slice(label);
    idx += label.len();
    info[idx] = context.len() as u8;
    idx += 1;
    info[idx..idx + context.len()].copy_from_slice(context);
    idx += context.len();

    let mut t = [0u8; 32];
    let mut t_len = 0usize;
    let mut counter = 1u8;
    let mut pos = 0usize;
    while pos < out.len() {
        let mut key_buf = [0u8; 256];
        let mut klen = 0usize;
        key_buf[..t_len].copy_from_slice(&t[..t_len]);
        klen += t_len;
        key_buf[klen..klen + idx].copy_from_slice(&info[..idx]);
        klen += idx;
        key_buf[klen] = counter;
        klen += 1;
        t = hmac_sha256(secret, &key_buf[..klen]);
        t_len = 32;
        let copy = (out.len() - pos).min(32);
        out[pos..pos + copy].copy_from_slice(&t[..copy]);
        pos += copy;
        counter += 1;
    }
}

fn derive_secret(secret: &[u8; 32], label: &[u8], transcript_hash: &[u8; 32]) -> [u8; 32] {
    let mut out = [0u8; 32];
    hkdf_expand_label(secret, label, transcript_hash, &mut out);
    out
}

// --- X25519 (TweetNaCl-style GF(2^255-19) Montgomery ladder) ---
type Fe = [i64; 16];

fn fe_car(o: &mut Fe) {
    for i in 0..16 {
        o[i] += 1 << 16;
        let c = o[i] >> 16;
        o[(i + 1) * if i < 15 { 1 } else { 0 }] += c - 1 + if i == 15 { 37 * (c - 1) } else { 0 };
        o[i] -= c << 16;
    }
}

fn fe_add(a: &Fe, b: &Fe) -> Fe {
    let mut o = [0i64; 16];
    for i in 0..16 {
        o[i] = a[i] + b[i];
    }
    o
}

fn fe_sub(a: &Fe, b: &Fe) -> Fe {
    let mut o = [0i64; 16];
    for i in 0..16 {
        o[i] = a[i] - b[i];
    }
    o
}

fn fe_mul(a: &Fe, b: &Fe) -> Fe {
    let mut t = [0i64; 31];
    for i in 0..16 {
        for j in 0..16 {
            t[i + j] += a[i] * b[j];
        }
    }
    for i in 0..15 {
        t[i] += 38 * t[i + 16];
    }
    let mut o = [0i64; 16];
    o.copy_from_slice(&t[..16]);
    fe_car(&mut o);
    fe_car(&mut o);
    o
}

fn fe_sq(a: &Fe) -> Fe {
    fe_mul(a, a)
}

fn fe_inv(i: &Fe) -> Fe {
    let mut c = *i;
    for a in (0..=253).rev() {
        c = fe_sq(&c);
        if a != 2 && a != 4 {
            c = fe_mul(&c, i);
        }
    }
    c
}

fn fe_sel(p: &mut Fe, q: &mut Fe, b: i64) {
    let c = !(b - 1);
    for i in 0..16 {
        let t = c & (p[i] ^ q[i]);
        p[i] ^= t;
        q[i] ^= t;
    }
}

fn fe_unpack(n: &[u8; 32]) -> Fe {
    let mut o = [0i64; 16];
    for i in 0..16 {
        o[i] = (n[2 * i] as i64) + ((n[2 * i + 1] as i64) << 8);
    }
    o[15] &= 0x7FFF;
    o
}

fn fe_pack(n: &Fe) -> [u8; 32] {
    let mut t = *n;
    fe_car(&mut t);
    fe_car(&mut t);
    fe_car(&mut t);
    let mut m = [0i64; 16];
    for _ in 0..2 {
        m[0] = t[0] - 0xFFED;
        for i in 1..15 {
            m[i] = t[i] - 0xFFFF - ((m[i - 1] >> 16) & 1);
            m[i - 1] &= 0xFFFF;
        }
        m[15] = t[15] - 0x7FFF - ((m[14] >> 16) & 1);
        let b = (m[15] >> 16) & 1;
        m[14] &= 0xFFFF;
        fe_sel(&mut t, &mut m, 1 - b);
    }
    let mut o = [0u8; 32];
    for i in 0..16 {
        o[2 * i] = (t[i] & 0xFF) as u8;
        o[2 * i + 1] = ((t[i] >> 8) & 0xFF) as u8;
    }
    o
}

fn x25519(scalar: &[u8; 32], point: &[u8; 32]) -> [u8; 32] {
    let mut z = *scalar;
    z[0] &= 248;
    z[31] &= 127;
    z[31] |= 64;
    let x = fe_unpack(point);
    let mut a = [0i64; 16];
    let mut b = x;
    let mut c = [0i64; 16];
    let mut d = [0i64; 16];
    a[0] = 1;
    d[0] = 1;
    let mut c121665 = [0i64; 16];
    c121665[0] = 0xDB41;
    c121665[1] = 1;

    for i in (0..=254).rev() {
        let r = ((z[i >> 3] >> (i & 7)) & 1) as i64;
        fe_sel(&mut a, &mut b, r);
        fe_sel(&mut c, &mut d, r);
        let mut e = fe_add(&a, &c);
        a = fe_sub(&a, &c);
        c = fe_add(&b, &d);
        b = fe_sub(&b, &d);
        d = fe_sq(&e);
        let f = fe_sq(&a);
        a = fe_mul(&c, &a);
        c = fe_mul(&b, &e);
        e = fe_add(&a, &c);
        a = fe_sub(&a, &c);
        b = fe_sq(&a);
        c = fe_sub(&d, &f);
        a = fe_mul(&c, &c121665);
        a = fe_add(&a, &d);
        c = fe_mul(&c, &a);
        a = fe_mul(&d, &f);
        d = fe_mul(&b, &x);
        b = fe_sq(&e);
        fe_sel(&mut a, &mut b, r);
        fe_sel(&mut c, &mut d, r);
    }
    let inv = fe_inv(&c);
    let out = fe_mul(&a, &inv);
    fe_pack(&out)
}

// --- AES-128-GCM ---
const SBOX: [u8; 256] = [
    0x63,0x7c,0x77,0x7b,0xf2,0x6b,0x6f,0xc5,0x30,0x01,0x67,0x2b,0xfe,0xd7,0xab,0x76,
    0xca,0x82,0xc9,0x7d,0xfa,0x59,0x47,0xf0,0xad,0xd4,0xa2,0xaf,0x9c,0xa4,0x72,0xc0,
    0xb7,0xfd,0x93,0x26,0x36,0x3f,0xf7,0xcc,0x34,0xa5,0xe5,0xf1,0x71,0xd8,0x31,0x15,
    0x04,0xc7,0x23,0xc3,0x18,0x96,0x05,0x9a,0x07,0x12,0x80,0xe2,0xeb,0x27,0xb2,0x75,
    0x09,0x83,0x2c,0x1a,0x1b,0x6e,0x5a,0xa0,0x52,0x3b,0xd6,0xb3,0x29,0xe3,0x2f,0x84,
    0x53,0xd1,0x00,0xed,0x20,0xfc,0xb1,0x5b,0x6a,0xcb,0xbe,0x39,0x4a,0x4c,0x58,0xcf,
    0xd0,0xef,0xaa,0xfb,0x43,0x4d,0x33,0x85,0x45,0xf9,0x02,0x7f,0x50,0x3c,0x9f,0xa8,
    0x51,0xa3,0x40,0x8f,0x92,0x9d,0x38,0xf5,0xbc,0xb6,0xda,0x21,0x10,0xff,0xf3,0xd2,
    0xcd,0x0c,0x13,0xec,0x5f,0x97,0x44,0x17,0xc4,0xa7,0x7e,0x3d,0x64,0x5d,0x19,0x73,
    0x60,0x81,0x4f,0xdc,0x22,0x2a,0x90,0x88,0x46,0xee,0xb8,0x14,0xde,0x5e,0x0b,0xdb,
    0xe0,0x32,0x3a,0x0a,0x49,0x06,0x24,0x5c,0xc2,0xd3,0xac,0x62,0x91,0x95,0xe4,0x79,
    0xe7,0xc8,0x37,0x6d,0x8d,0xd5,0x4e,0xa9,0x6c,0x56,0xf4,0xea,0x65,0x7a,0xae,0x08,
    0xba,0x78,0x25,0x2e,0x1c,0xa6,0xb4,0xc6,0xe8,0xdd,0x74,0x1f,0x4b,0xbd,0x8b,0x8a,
    0x70,0x3e,0xb5,0x66,0x48,0x03,0xf6,0x0e,0x61,0x35,0x57,0xb9,0x86,0xc1,0x1d,0x9e,
    0xe1,0xf8,0x98,0x11,0x69,0xd9,0x8e,0x94,0x9b,0x1e,0x87,0xe9,0xce,0x55,0x28,0xdf,
    0x8c,0xa1,0x89,0x0d,0xbf,0xe6,0x42,0x68,0x41,0x99,0x2d,0x0f,0xb0,0x54,0xbb,0x16,
];

fn xtime(x: u8) -> u8 {
    (x << 1) ^ if x & 0x80 != 0 { 0x1B } else { 0 }
}

fn aes128_key_schedule(key: &[u8; 16]) -> [[u8; 16]; 11] {
    let mut rk = [[0u8; 16]; 11];
    rk[0] = *key;
    let rcon = [0x01u8, 0x02, 0x04, 0x08, 0x10, 0x20, 0x40, 0x80, 0x1B, 0x36];
    for r in 1..=10 {
        let prev = rk[r - 1];
        let mut cur = [0u8; 16];
        cur[0] = prev[0] ^ SBOX[prev[13] as usize] ^ rcon[r - 1];
        cur[1] = prev[1] ^ SBOX[prev[14] as usize];
        cur[2] = prev[2] ^ SBOX[prev[15] as usize];
        cur[3] = prev[3] ^ SBOX[prev[12] as usize];
        for i in 4..16 {
            cur[i] = prev[i] ^ cur[i - 4];
        }
        rk[r] = cur;
    }
    rk
}

fn aes128_encrypt_block(rk: &[[u8; 16]; 11], input: &[u8; 16]) -> [u8; 16] {
    let mut s = *input;
    for i in 0..16 {
        s[i] ^= rk[0][i];
    }
    for r in 1..=10 {
        for b in s.iter_mut() {
            *b = SBOX[*b as usize];
        }
        let t = s;
        s[1] = t[5]; s[5] = t[9]; s[9] = t[13]; s[13] = t[1];
        s[2] = t[10]; s[6] = t[14]; s[10] = t[2]; s[14] = t[6];
        s[3] = t[15]; s[7] = t[3]; s[11] = t[7]; s[15] = t[11];
        if r < 10 {
            for col in 0..4 {
                let i = col * 4;
                let a0 = s[i];
                let a1 = s[i + 1];
                let a2 = s[i + 2];
                let a3 = s[i + 3];
                let t = a0 ^ a1 ^ a2 ^ a3;
                s[i] ^= t ^ xtime(a0 ^ a1);
                s[i + 1] ^= t ^ xtime(a1 ^ a2);
                s[i + 2] ^= t ^ xtime(a2 ^ a3);
                s[i + 3] ^= t ^ xtime(a3 ^ a0);
            }
        }
        for i in 0..16 {
            s[i] ^= rk[r][i];
        }
    }
    s
}

fn gf128_mul(x: &[u8; 16], y: &[u8; 16]) -> [u8; 16] {
    let mut z = [0u8; 16];
    let mut v = *y;
    for i in 0..128 {
        if (x[i / 8] >> (7 - (i % 8))) & 1 != 0 {
            for j in 0..16 {
                z[j] ^= v[j];
            }
        }
        let lsb = v[15] & 1;
        for j in (1..16).rev() {
            v[j] = (v[j] >> 1) | ((v[j - 1] & 1) << 7);
        }
        v[0] >>= 1;
        if lsb != 0 {
            v[0] ^= 0xE1;
        }
    }
    z
}

fn ghash(h: &[u8; 16], aad: &[u8], ct: &[u8]) -> [u8; 16] {
    let mut y = [0u8; 16];
    for chunk in aad.chunks(16) {
        for (i, &b) in chunk.iter().enumerate() {
            y[i] ^= b;
        }
        y = gf128_mul(&y, h);
    }
    for chunk in ct.chunks(16) {
        for (i, &b) in chunk.iter().enumerate() {
            y[i] ^= b;
        }
        y = gf128_mul(&y, h);
    }
    let aad_bits = (aad.len() as u64) * 8;
    let ct_bits = (ct.len() as u64) * 8;
    let mut len_blk = [0u8; 16];
    len_blk[..8].copy_from_slice(&aad_bits.to_be_bytes());
    len_blk[8..].copy_from_slice(&ct_bits.to_be_bytes());
    for i in 0..16 {
        y[i] ^= len_blk[i];
    }
    gf128_mul(&y, h)
}

fn aes128_gcm_encrypt(
    key: &[u8; 16],
    nonce: &[u8; 12],
    aad: &[u8],
    plaintext: &[u8],
    out: &mut [u8],
) -> usize {
    let rk = aes128_key_schedule(key);
    let h = aes128_encrypt_block(&rk, &[0u8; 16]);
    let mut j0 = [0u8; 16];
    j0[..12].copy_from_slice(nonce);
    j0[15] = 1;
    let tag_mask = aes128_encrypt_block(&rk, &j0);

    let mut ctr = j0;
    let mut pos = 0usize;
    while pos < plaintext.len() {
        let val = u32::from_be_bytes([ctr[12], ctr[13], ctr[14], ctr[15]]).wrapping_add(1);
        ctr[12..16].copy_from_slice(&val.to_be_bytes());
        let ks = aes128_encrypt_block(&rk, &ctr);
        let take = (plaintext.len() - pos).min(16);
        for i in 0..take {
            out[pos + i] = plaintext[pos + i] ^ ks[i];
        }
        pos += take;
    }
    let mut tag = ghash(&h, aad, &out[..plaintext.len()]);
    for i in 0..16 {
        tag[i] ^= tag_mask[i];
    }
    out[plaintext.len()..plaintext.len() + 16].copy_from_slice(&tag);
    plaintext.len() + 16
}

fn aes128_gcm_decrypt(
    key: &[u8; 16],
    nonce: &[u8; 12],
    aad: &[u8],
    ct_and_tag: &[u8],
    out: &mut [u8],
) -> Option<usize> {
    if ct_and_tag.len() < 16 {
        return None;
    }
    let ct_len = ct_and_tag.len() - 16;
    let ct = &ct_and_tag[..ct_len];
    let tag = &ct_and_tag[ct_len..];

    let rk = aes128_key_schedule(key);
    let h = aes128_encrypt_block(&rk, &[0u8; 16]);
    let mut j0 = [0u8; 16];
    j0[..12].copy_from_slice(nonce);
    j0[15] = 1;
    let tag_mask = aes128_encrypt_block(&rk, &j0);

    let mut expected = ghash(&h, aad, ct);
    let mut diff = 0u8;
    for i in 0..16 {
        expected[i] ^= tag_mask[i];
        diff |= expected[i] ^ tag[i];
    }
    if diff != 0 {
        return None;
    }

    let mut ctr = j0;
    let mut pos = 0usize;
    while pos < ct_len {
        let val = u32::from_be_bytes([ctr[12], ctr[13], ctr[14], ctr[15]]).wrapping_add(1);
        ctr[12..16].copy_from_slice(&val.to_be_bytes());
        let ks = aes128_encrypt_block(&rk, &ctr);
        let take = (ct_len - pos).min(16);
        for i in 0..take {
            out[pos + i] = ct[pos + i] ^ ks[i];
        }
        pos += take;
    }
    Some(ct_len)
}

struct TrafficKeys {
    key: [u8; 16],
    iv: [u8; 12],
    seq: u64,
}

impl TrafficKeys {
    fn from_secret(secret: &[u8; 32]) -> Self {
        let mut key = [0u8; 16];
        let mut iv = [0u8; 12];
        hkdf_expand_label(secret, b"key", b"", &mut key);
        hkdf_expand_label(secret, b"iv", b"", &mut iv);
        Self { key, iv, seq: 0 }
    }

    fn nonce(&self) -> [u8; 12] {
        let mut n = self.iv;
        let seq_bytes = self.seq.to_be_bytes();
        for i in 0..8 {
            n[4 + i] ^= seq_bytes[i];
        }
        n
    }

    fn encrypt_record(&mut self, inner_type: u8, payload: &[u8], out: &mut [u8]) -> usize {
        let mut plain = [0u8; 1024];
        plain[..payload.len()].copy_from_slice(payload);
        plain[payload.len()] = inner_type;
        let plain_len = payload.len() + 1;
        let ct_len = plain_len + 16;
        let aad = [0x17u8, 0x03, 0x03, (ct_len >> 8) as u8, ct_len as u8];
        out[..5].copy_from_slice(&aad);
        let nonce = self.nonce();
        aes128_gcm_encrypt(&self.key, &nonce, &aad, &plain[..plain_len], &mut out[5..]);
        self.seq += 1;
        5 + ct_len
    }

    fn decrypt_record(&mut self, record_hdr: &[u8; 5], ct: &[u8], out: &mut [u8]) -> Option<(u8, usize)> {
        let nonce = self.nonce();
        let len = aes128_gcm_decrypt(&self.key, &nonce, record_hdr, ct, out)?;
        self.seq += 1;
        let mut end = len;
        while end > 0 && out[end - 1] == 0 {
            end -= 1;
        }
        if end == 0 {
            return None;
        }
        let inner_type = out[end - 1];
        Some((inner_type, end - 1))
    }
}

fn rdtsc_seed() -> [u8; 32] {
    let mut out = [0u8; 32];
    let mut state = 0x9E37_79B9_7F4A_7C15u64;
    for chunk in out.chunks_mut(8) {
        let lo: u32;
        let hi: u32;
        unsafe {
            core::arch::asm!("rdtsc", out("eax") lo, out("edx") hi, options(nomem, nostack));
        }
        state ^= ((hi as u64) << 32) | (lo as u64);
        state = state.wrapping_mul(6364136223846793005).wrapping_add(1442695040888963407);
        chunk.copy_from_slice(&state.to_le_bytes());
    }
    out
}

fn tls12_p_sha256(secret: &[u8], label: &[u8], seed: &[u8], out: &mut [u8]) {
    let mut a = [0u8; 32];
    let mut lseed = [0u8; 128];
    lseed[..label.len()].copy_from_slice(label);
    lseed[label.len()..label.len() + seed.len()].copy_from_slice(seed);
    let lseed_len = label.len() + seed.len();
    a = hmac_sha256(secret, &lseed[..lseed_len]);

    let mut pos = 0usize;
    while pos < out.len() {
        let mut buf = [0u8; 160];
        buf[..32].copy_from_slice(&a);
        buf[32..32 + lseed_len].copy_from_slice(&lseed[..lseed_len]);
        let blk = hmac_sha256(secret, &buf[..32 + lseed_len]);
        let copy = (out.len() - pos).min(32);
        out[pos..pos + copy].copy_from_slice(&blk[..copy]);
        pos += copy;
        if pos < out.len() {
            a = hmac_sha256(secret, &a);
        }
    }
}

struct Tls12Keys {
    key: [u8; 16],
    iv: [u8; 4],
    seq: u64,
}

impl Tls12Keys {
    fn encrypt_record(&mut self, rtype: u8, payload: &[u8], out: &mut [u8]) -> usize {
        let seq_bytes = self.seq.to_be_bytes();
        let mut nonce = [0u8; 12];
        nonce[..4].copy_from_slice(&self.iv);
        nonce[4..12].copy_from_slice(&seq_bytes);

        let mut aad = [0u8; 13];
        aad[..8].copy_from_slice(&seq_bytes);
        aad[8] = rtype;
        aad[9] = 0x03;
        aad[10] = 0x03;
        aad[11..13].copy_from_slice(&(payload.len() as u16).to_be_bytes());

        out[0] = rtype;
        out[1] = 0x03;
        out[2] = 0x03;
        let rec_len = 8 + payload.len() + 16;
        out[3..5].copy_from_slice(&(rec_len as u16).to_be_bytes());
        out[5..13].copy_from_slice(&seq_bytes);
        aes128_gcm_encrypt(&self.key, &nonce, &aad, payload, &mut out[13..]);
        self.seq += 1;
        5 + rec_len
    }

    fn decrypt_record(&mut self, rtype: u8, payload: &[u8], out: &mut [u8]) -> Option<usize> {
        if payload.len() < 8 + 16 {
            return None;
        }
        let mut nonce = [0u8; 12];
        nonce[..4].copy_from_slice(&self.iv);
        nonce[4..12].copy_from_slice(&payload[..8]);
        let pt_len = payload.len() - 8 - 16;
        let mut aad = [0u8; 13];
        aad[..8].copy_from_slice(&self.seq.to_be_bytes());
        aad[8] = rtype;
        aad[9] = 0x03;
        aad[10] = 0x03;
        aad[11..13].copy_from_slice(&(pt_len as u16).to_be_bytes());
        let dec = aes128_gcm_decrypt(&self.key, &nonce, &aad, &payload[8..], out)?;
        self.seq += 1;
        Some(dec)
    }
}

pub fn tls_http_get<T: Transport>(
    transport: &mut T,
    host: &[u8],
    path: &[u8],
    output: &mut [u8],
) -> Option<usize> {
    let client_priv = rdtsc_seed();
    let mut base = [0u8; 32];
    base[0] = 9;
    let client_pub = x25519(&client_priv, &base);
    let client_random = rdtsc_seed();
    let session_id = rdtsc_seed();

    let mut ch = [0u8; 512];
    let mut p = 5usize; // skip record hdr
    ch[p] = 0x01; // ClientHello
    p += 4; // skip hs len
    let hs_start = p;
    ch[p] = 0x03;
    ch[p + 1] = 0x03;
    p += 2;
    ch[p..p + 32].copy_from_slice(&client_random);
    p += 32;
    ch[p] = 32;
    p += 1;
    ch[p..p + 32].copy_from_slice(&session_id);
    p += 32;
    // Cipher suites: TLS_AES_128_GCM_SHA256 (0x1301),
    // TLS_ECDHE_RSA_WITH_AES_128_GCM_SHA256 (0xC02F),
    // TLS_ECDHE_ECDSA_WITH_AES_128_GCM_SHA256 (0xC02B)
    ch[p..p + 8].copy_from_slice(&[0x00, 0x06, 0x13, 0x01, 0xC0, 0x2F, 0xC0, 0x2B]);
    p += 8;
    // Compression methods: null
    ch[p..p + 2].copy_from_slice(&[0x01, 0x00]);
    p += 2;
    let ext_len_pos = p;
    p += 2;
    let ext_start = p;

    // server_name (0x0000)
    let sni_len = 5 + host.len();
    ch[p..p + 2].copy_from_slice(&[0x00, 0x00]);
    ch[p + 2..p + 4].copy_from_slice(&(sni_len as u16).to_be_bytes());
    ch[p + 4..p + 6].copy_from_slice(&((sni_len - 2) as u16).to_be_bytes());
    ch[p + 6] = 0;
    ch[p + 7..p + 9].copy_from_slice(&(host.len() as u16).to_be_bytes());
    ch[p + 9..p + 9 + host.len()].copy_from_slice(host);
    p += 4 + sni_len;

    // supported_groups (0x000A): x25519 (0x001D)
    ch[p..p + 8].copy_from_slice(&[0x00, 0x0A, 0x00, 0x04, 0x00, 0x02, 0x00, 0x1D]);
    p += 8;

    // signature_algorithms (0x000D)
    ch[p..p + 18].copy_from_slice(&[
        0x00, 0x0D, 0x00, 0x0E, 0x00, 0x0C,
        0x04, 0x03, 0x08, 0x04, 0x04, 0x01, 0x05, 0x03, 0x08, 0x05, 0x05, 0x01,
    ]);
    p += 18;

    // supported_versions (0x002B): TLS 1.3 (0x0304) + TLS 1.2 (0x0303)
    ch[p..p + 9].copy_from_slice(&[0x00, 0x2B, 0x00, 0x05, 0x04, 0x03, 0x04, 0x03, 0x03]);
    p += 9;

    // ec_point_formats (0x000B): uncompressed
    ch[p..p + 6].copy_from_slice(&[0x00, 0x0B, 0x00, 0x02, 0x01, 0x00]);
    p += 6;

    // key_share (0x0033): x25519 (0x001D, 32 bytes)
    ch[p..p + 10].copy_from_slice(&[0x00, 0x33, 0x00, 0x26, 0x00, 0x24, 0x00, 0x1D, 0x00, 0x20]);
    p += 10;
    ch[p..p + 32].copy_from_slice(&client_pub);
    p += 32;

    let ext_len = (p - ext_start) as u16;
    ch[ext_len_pos..ext_len_pos + 2].copy_from_slice(&ext_len.to_be_bytes());
    let hs_len = (p - hs_start) as u32;
    ch[6] = (hs_len >> 16) as u8;
    ch[7] = (hs_len >> 8) as u8;
    ch[8] = hs_len as u8;
    let rec_len = (p - 5) as u16;
    ch[0] = 0x16;
    ch[1] = 0x03;
    ch[2] = 0x01;
    ch[3] = (rec_len >> 8) as u8;
    ch[4] = rec_len as u8;

    let mut transcript = Sha256::new();
    transcript.update(&ch[5..p]);
    if !transport.write_all(&ch[..p]) {
        return None;
    }

    static mut TLS_RX_BUF: [u8; 20480] = [0u8; 20480];
    static mut TLS_DEC_BUF: [u8; 16640] = [0u8; 16640];
    static mut TLS_HS12_BUF: [u8; 16384] = [0u8; 16384];
    let rx_buf = unsafe { &mut *core::ptr::addr_of_mut!(TLS_RX_BUF) };
    let dec_buf = unsafe { &mut *core::ptr::addr_of_mut!(TLS_DEC_BUF) };
    let hs12_buf = unsafe { &mut *core::ptr::addr_of_mut!(TLS_HS12_BUF) };
    let mut rx_len = 0usize;
    let mut hs12_len = 0usize;
    let mut server_pub = [0u8; 32];
    let mut got_sh = false;
    let mut is_tls12 = false;
    let mut server_random = [0u8; 32];
    let mut tls12_master = [0u8; 48];
    let mut tls12_c_keys: Option<Tls12Keys> = None;
    let mut tls12_s_keys: Option<Tls12Keys> = None;
    let mut tls12_s_encrypted = false;
    let mut s_hs: Option<TrafficKeys> = None;
    let mut c_hs_secret = [0u8; 32];
    let mut master_secret = [0u8; 32];
    let mut s_ap: Option<TrafficKeys> = None;
    let mut c_ap: Option<TrafficKeys> = None;
    let mut handshake_done = false;
    let mut app_total = 0usize;

    loop {
        while rx_len >= 5 {
            let rtype = rx_buf[0];
            let rlen = u16::from_be_bytes([rx_buf[3], rx_buf[4]]) as usize;
            if 5 + rlen > rx_len {
                break;
            }
            let mut hdr = [0u8; 5];
            hdr.copy_from_slice(&rx_buf[..5]);
            let payload = &rx_buf[5..5 + rlen];

            if rtype == 0x14 {
                if is_tls12 {
                    tls12_s_encrypted = true;
                }
            } else if rtype == 0x15 {
                if is_tls12 && tls12_s_encrypted {
                    return if app_total > 0 { Some(app_total) } else { None };
                }
                if app_total > 0 {
                    rx_buf.copy_within(5 + rlen..rx_len, 0);
                    rx_len -= 5 + rlen;
                    break;
                }
                return None;
            } else if rtype == 0x16 && !got_sh {
                // ServerHello
                transcript.update(payload);
                if payload.len() < 42 || payload[0] != 0x02 {
                    return None;
                }
                server_random.copy_from_slice(&payload[6..38]);
                let sid_len = payload[38] as usize;
                let mut idx = 39 + sid_len + 3; // skip cipher + comp
                if idx + 2 > payload.len() {
                    return None;
                }
                let ext_end = idx + 2 + u16::from_be_bytes([payload[idx], payload[idx + 1]]) as usize;
                idx += 2;
                let mut found_key = false;
                let mut selected_v13 = false;
                while idx + 4 <= ext_end && idx + 4 <= payload.len() {
                    let etype = u16::from_be_bytes([payload[idx], payload[idx + 1]]);
                    let elen = u16::from_be_bytes([payload[idx + 2], payload[idx + 3]]) as usize;
                    idx += 4;
                    if etype == 0x002B && elen >= 2 && idx + 2 <= payload.len() {
                        if payload[idx] == 0x03 && payload[idx + 1] == 0x04 {
                            selected_v13 = true;
                        }
                    } else if etype == 0x0033 && elen >= 36 && idx + 36 <= payload.len() {
                        let grp = u16::from_be_bytes([payload[idx], payload[idx + 1]]);
                        let klen = u16::from_be_bytes([payload[idx + 2], payload[idx + 3]]) as usize;
                        if grp == 0x001D && klen == 32 {
                            server_pub.copy_from_slice(&payload[idx + 4..idx + 36]);
                            found_key = true;
                        }
                    }
                    idx += elen;
                }
                if selected_v13 && found_key {
                    let shared = x25519(&client_priv, &server_pub);
                    let empty_hash = sha256(b"");
                    let early = hkdf_extract(&[0u8; 32], &[0u8; 32]);
                    let derived1 = derive_secret(&early, b"derived", &empty_hash);
                    let hs_secret = hkdf_extract(&derived1, &shared);
                    let ch_sh_hash = transcript.finalize();
                    c_hs_secret = derive_secret(&hs_secret, b"c hs traffic", &ch_sh_hash);
                    let s_hs_secret = derive_secret(&hs_secret, b"s hs traffic", &ch_sh_hash);
                    s_hs = Some(TrafficKeys::from_secret(&s_hs_secret));
                    let derived2 = derive_secret(&hs_secret, b"derived", &empty_hash);
                    master_secret = hkdf_extract(&derived2, &[0u8; 32]);
                    got_sh = true;
                } else {
                    is_tls12 = true;
                    got_sh = true;
                }
            } else if rtype == 0x16 && is_tls12 {
                if tls12_s_encrypted {
                    let key = tls12_s_keys.as_mut()?;
                    let _ = key.decrypt_record(0x16, payload, dec_buf)?;
                    let mut req = [0u8; 512];
                    let mut rpos = 0usize;
                    for part in [
                        b"GET " as &[u8],
                        path,
                        b" HTTP/1.1\r\nHost: ",
                        host,
                        b"\r\nUser-Agent: ttlOS/0.1\r\nAccept: text/html,*/*\r\nAccept-Encoding: identity\r\nConnection: close\r\n\r\n",
                    ] {
                        req[rpos..rpos + part.len()].copy_from_slice(part);
                        rpos += part.len();
                    }
                    let mut app_rec = [0u8; 700];
                    let a_sz = tls12_c_keys.as_mut()?.encrypt_record(0x17, &req[..rpos], &mut app_rec);
                    if !transport.write_all(&app_rec[..a_sz]) {
                        return None;
                    }
                    handshake_done = true;
                } else {
                    let take = payload.len().min(hs12_buf.len() - hs12_len);
                    hs12_buf[hs12_len..hs12_len + take].copy_from_slice(&payload[..take]);
                    hs12_len += take;
                    let mut hp = 0usize;
                    while hp + 4 <= hs12_len {
                        let mtype = hs12_buf[hp];
                        let mlen = ((hs12_buf[hp + 1] as usize) << 16)
                            | ((hs12_buf[hp + 2] as usize) << 8)
                            | (hs12_buf[hp + 3] as usize);
                        if hp + 4 + mlen > hs12_len {
                            break;
                        }
                        let msg = &hs12_buf[hp..hp + 4 + mlen];
                        transcript.update(msg);
                        if mtype == 0x0C && mlen >= 36 {
                            let body = &msg[4..];
                            if body[0] == 0x03 && body[1] == 0x00 && body[2] == 0x1D && body[3] == 32 {
                                server_pub.copy_from_slice(&body[4..36]);
                            } else {
                                return None;
                            }
                        } else if mtype == 0x0E {
                            let pre = x25519(&client_priv, &server_pub);
                            let mut seed = [0u8; 64];
                            seed[..32].copy_from_slice(&client_random);
                            seed[32..].copy_from_slice(&server_random);
                            tls12_p_sha256(&pre, b"master secret", &seed, &mut tls12_master);
                            let mut kseed = [0u8; 64];
                            kseed[..32].copy_from_slice(&server_random);
                            kseed[32..].copy_from_slice(&client_random);
                            let mut kb = [0u8; 40];
                            tls12_p_sha256(&tls12_master, b"key expansion", &kseed, &mut kb);
                            let mut ck = [0u8; 16];
                            let mut sk = [0u8; 16];
                            let mut civ = [0u8; 4];
                            let mut siv = [0u8; 4];
                            ck.copy_from_slice(&kb[0..16]);
                            sk.copy_from_slice(&kb[16..32]);
                            civ.copy_from_slice(&kb[32..36]);
                            siv.copy_from_slice(&kb[36..40]);
                            tls12_c_keys = Some(Tls12Keys { key: ck, iv: civ, seq: 0 });
                            tls12_s_keys = Some(Tls12Keys { key: sk, iv: siv, seq: 0 });

                            let mut cke = [0u8; 42];
                            cke[0] = 0x16; cke[1] = 0x03; cke[2] = 0x03; cke[3] = 0; cke[4] = 37;
                            cke[5] = 0x10; cke[8] = 33; cke[9] = 32;
                            cke[10..42].copy_from_slice(&client_pub);
                            transcript.update(&cke[5..42]);

                            let fin_hash = transcript.finalize();
                            let mut vd = [0u8; 12];
                            tls12_p_sha256(&tls12_master, b"client finished", &fin_hash, &mut vd);
                            let mut fin_msg = [0u8; 16];
                            fin_msg[0] = 0x14;
                            fin_msg[3] = 12;
                            fin_msg[4..16].copy_from_slice(&vd);
                            let mut fin_rec = [0u8; 64];
                            let fsz = tls12_c_keys.as_mut()?.encrypt_record(0x16, &fin_msg, &mut fin_rec);
                            let ccs = [0x14u8, 0x03, 0x03, 0x00, 0x01, 0x01];
                            if !transport.write_all(&cke)
                                || !transport.write_all(&ccs)
                                || !transport.write_all(&fin_rec[..fsz])
                            {
                                return None;
                            }
                        }
                        hp += 4 + mlen;
                    }
                    if hp > 0 {
                        hs12_buf.copy_within(hp..hs12_len, 0);
                        hs12_len -= hp;
                    }
                }
            } else if rtype == 0x17 && is_tls12 {
                let key = tls12_s_keys.as_mut()?;
                let dlen = key.decrypt_record(0x17, payload, dec_buf)?;
                let space = output.len().saturating_sub(app_total);
                let copy = dlen.min(space);
                output[app_total..app_total + copy].copy_from_slice(&dec_buf[..copy]);
                app_total += copy;
            } else if rtype == 0x17 {
                if !handshake_done {
                    let key = s_hs.as_mut()?;
                    let (inner_type, dlen) = key.decrypt_record(&hdr, payload, dec_buf)?;
                    if inner_type == 0x16 {
                        let mut hp = 0usize;
                        while hp + 4 <= dlen {
                            let mtype = dec_buf[hp];
                            let mlen = ((dec_buf[hp + 1] as usize) << 16)
                                | ((dec_buf[hp + 2] as usize) << 8)
                                | (dec_buf[hp + 3] as usize);
                            if hp + 4 + mlen > dlen {
                                break;
                            }
                            transcript.update(&dec_buf[hp..hp + 4 + mlen]);
                            hp += 4 + mlen;
                            if mtype == 20 {
                                // Server Finished
                                let fin_hash = transcript.finalize();
                                let c_ap_sec = derive_secret(&master_secret, b"c ap traffic", &fin_hash);
                                let s_ap_sec = derive_secret(&master_secret, b"s ap traffic", &fin_hash);
                                c_ap = Some(TrafficKeys::from_secret(&c_ap_sec));
                                s_ap = Some(TrafficKeys::from_secret(&s_ap_sec));

                                let mut fin_key = [0u8; 32];
                                hkdf_expand_label(&c_hs_secret, b"finished", b"", &mut fin_key);
                                let verify_data = hmac_sha256(&fin_key, &fin_hash);
                                let mut c_fin = [0u8; 36];
                                c_fin[0] = 20;
                                c_fin[3] = 32;
                                c_fin[4..36].copy_from_slice(&verify_data);
                                let mut c_hs = TrafficKeys::from_secret(&c_hs_secret);
                                let mut out_rec = [0u8; 128];
                                let r_sz = c_hs.encrypt_record(0x16, &c_fin, &mut out_rec);
                                if !transport.write_all(&out_rec[..r_sz]) {
                                    return None;
                                }

                                // Send HTTP/1.0 GET over TLS 1.3
                                let mut req = [0u8; 512];
                                let mut rpos = 0usize;
                                for part in [
                                    b"GET " as &[u8],
                                    path,
                                    b" HTTP/1.1\r\nHost: ",
                                    host,
                                    b"\r\nUser-Agent: ttlOS/0.1\r\nAccept: text/html,*/*\r\nAccept-Encoding: identity\r\nConnection: close\r\n\r\n",
                                ] {
                                    req[rpos..rpos + part.len()].copy_from_slice(part);
                                    rpos += part.len();
                                }
                                let mut app_rec = [0u8; 700];
                                let a_sz = c_ap.as_mut()?.encrypt_record(0x17, &req[..rpos], &mut app_rec);
                                if !transport.write_all(&app_rec[..a_sz]) {
                                    return None;
                                }
                                handshake_done = true;
                                break;
                            }
                        }
                    }
                } else {
                    let key = s_ap.as_mut()?;
                    let (inner_type, dlen) = key.decrypt_record(&hdr, payload, dec_buf)?;
                    if inner_type == 0x17 {
                        let space = output.len().saturating_sub(app_total);
                        let copy = dlen.min(space);
                        output[app_total..app_total + copy].copy_from_slice(&dec_buf[..copy]);
                        app_total += copy;
                    } else if inner_type == 0x15 {
                        rx_buf.copy_within(5 + rlen..rx_len, 0);
                        rx_len -= 5 + rlen;
                        return if app_total > 0 { Some(app_total) } else { None };
                    }
                }
            }

            rx_buf.copy_within(5 + rlen..rx_len, 0);
            rx_len -= 5 + rlen;
        }

        if rx_len == rx_buf.len() {
            return if app_total > 0 { Some(app_total) } else { None };
        }
        match transport.read_some(&mut rx_buf[rx_len..]) {
            Some(0) | None => {
                return if app_total > 0 { Some(app_total) } else { None };
            }
            Some(n) => rx_len += n,
        }
    }
}
