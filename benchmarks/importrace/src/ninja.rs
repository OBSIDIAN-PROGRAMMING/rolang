use std::ffi::c_void;
#[link(name = "crypto")]
extern "C" {
    fn EVP_CIPHER_CTX_new() -> *mut c_void;
    fn EVP_CIPHER_CTX_free(ctx: *mut c_void);
    fn EVP_chacha20_poly1305() -> *const c_void;
    fn EVP_EncryptInit_ex(ctx: *mut c_void, cipher: *const c_void, eng: *const c_void, key: *const u8, iv: *const u8) -> i32;
    fn EVP_EncryptUpdate(ctx: *mut c_void, out: *mut u8, outl: *mut i32, inp: *const u8, inl: i32) -> i32;
    fn EVP_EncryptFinal_ex(ctx: *mut c_void, out: *mut u8, outl: *mut i32) -> i32;
    fn EVP_DecryptInit_ex(ctx: *mut c_void, cipher: *const c_void, eng: *const c_void, key: *const u8, iv: *const u8) -> i32;
    fn EVP_DecryptUpdate(ctx: *mut c_void, out: *mut u8, outl: *mut i32, inp: *const u8, inl: i32) -> i32;
    fn EVP_DecryptFinal_ex(ctx: *mut c_void, out: *mut u8, outl: *mut i32) -> i32;
    fn EVP_CIPHER_CTX_ctrl(ctx: *mut c_void, ty: i32, arg: i32, ptr: *mut c_void) -> i32;
    fn RAND_bytes(buf: *mut u8, num: i32) -> i32;
    fn PKCS5_PBKDF2_HMAC(pass: *const u8, passlen: i32, salt: *const u8, slen: i32, iter: i32, digest: *const c_void, keylen: i32, out: *mut u8) -> i32;
    fn EVP_sha256() -> *const c_void;
}
const EVP_CTRL_AEAD_SET_IVLEN: i32 = 9;
const EVP_CTRL_AEAD_GET_TAG: i32 = 16;
const EVP_CTRL_AEAD_SET_TAG: i32 = 17;
fn main() {
    let mut key = [0u8; 32];
    unsafe {
        PKCS5_PBKDF2_HMAC(b"race-passphrase-1".as_ptr(), 18, b"RoLang ninja_crypt v1".as_ptr(), 21, 100000, EVP_sha256(), 32, key.as_mut_ptr());
    }
    let mut msg = [0u8; 1024];
    for i in 0..64 { msg[i*16..i*16+16].copy_from_slice(b"0123456789abcdef"); }
    let mut t: i64 = 0;
    let (mut nonce, mut ct, mut pt, mut tag) = ([0u8; 12], [0u8; 1100], [0u8; 1100], [0u8; 16]);
    for _ in 0..3000 {
        unsafe {
            RAND_bytes(nonce.as_mut_ptr(), 12);
            let mut ctx = EVP_CIPHER_CTX_new();
            let mut outl: i32 = 0;
            EVP_EncryptInit_ex(ctx, EVP_chacha20_poly1305(), std::ptr::null(), std::ptr::null(), std::ptr::null());
            EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_AEAD_SET_IVLEN, 12, std::ptr::null_mut());
            EVP_EncryptInit_ex(ctx, std::ptr::null(), std::ptr::null(), key.as_ptr(), nonce.as_ptr());
            EVP_EncryptUpdate(ctx, ct.as_mut_ptr(), &mut outl, msg.as_ptr(), 1024);
            let mut clen = outl;
            EVP_EncryptFinal_ex(ctx, ct.as_mut_ptr().add(clen as usize), &mut outl);
            clen += outl;
            EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_AEAD_GET_TAG, 16, tag.as_mut_ptr() as *mut c_void);
            EVP_CIPHER_CTX_free(ctx);
            ctx = EVP_CIPHER_CTX_new();
            EVP_DecryptInit_ex(ctx, EVP_chacha20_poly1305(), std::ptr::null(), std::ptr::null(), std::ptr::null());
            EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_AEAD_SET_IVLEN, 12, std::ptr::null_mut());
            EVP_DecryptInit_ex(ctx, std::ptr::null(), std::ptr::null(), key.as_ptr(), nonce.as_ptr());
            EVP_DecryptUpdate(ctx, pt.as_mut_ptr(), &mut outl, ct.as_ptr(), clen);
            let mut plen = outl;
            EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_AEAD_SET_TAG, 16, tag.as_mut_ptr() as *mut c_void);
            if EVP_DecryptFinal_ex(ctx, pt.as_mut_ptr().add(plen as usize), &mut outl) > 0 {
                plen += outl;
                t += plen as i64;
                if plen == 1024 && pt[..1024] == msg { t += 1; }
            }
            EVP_CIPHER_CTX_free(ctx);
        }
    }
    println!("t={}", t);
}
