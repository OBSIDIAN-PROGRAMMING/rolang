#include <stdio.h>
#include <string.h>
#include <openssl/evp.h>
#include <openssl/rand.h>
#include <openssl/kdf.h>
int main(void){
    unsigned char key[32];
    PKCS5_PBKDF2_HMAC("race-passphrase-1", 18, (const unsigned char*)"RoLang ninja_crypt v1", 21, 100000, EVP_sha256(), 32, key);
    static unsigned char msg[1024];
    for(int i=0;i<64;i++) memcpy(msg+i*16, "0123456789abcdef", 16);
    long long t=0;
    unsigned char nonce[12], ct[1100], pt[1100], tag[16];
    for(int i=0;i<3000;i++){
        RAND_bytes(nonce,12);
        EVP_CIPHER_CTX*ctx=EVP_CIPHER_CTX_new();
        int len=0, clen=0;
        EVP_EncryptInit_ex(ctx, EVP_chacha20_poly1305(), NULL, NULL, NULL);
        EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_AEAD_SET_IVLEN, 12, NULL);
        EVP_EncryptInit_ex(ctx, NULL, NULL, key, nonce);
        EVP_EncryptUpdate(ctx, ct, &len, msg, 1024); clen=len;
        EVP_EncryptFinal_ex(ctx, ct+clen, &len); clen+=len;
        EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_AEAD_GET_TAG, 16, tag);
        EVP_CIPHER_CTX_free(ctx);
        ctx=EVP_CIPHER_CTX_new();
        EVP_DecryptInit_ex(ctx, EVP_chacha20_poly1305(), NULL, NULL, NULL);
        EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_AEAD_SET_IVLEN, 12, NULL);
        EVP_DecryptInit_ex(ctx, NULL, NULL, key, nonce);
        EVP_DecryptUpdate(ctx, pt, &len, ct, clen);
        EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_AEAD_SET_TAG, 16, tag);
        int plen=len;
        if(EVP_DecryptFinal_ex(ctx, pt+plen, &len)>0){ plen+=len; t+=plen; if(plen==1024 && !memcmp(pt,msg,1024)) t+=1; }
        EVP_CIPHER_CTX_free(ctx);
    }
    printf("t=%lld\n", t);
    return 0;
}
