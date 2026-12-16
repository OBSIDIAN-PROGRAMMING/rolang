package main

/*
#cgo LDFLAGS: -lcrypto
#include <openssl/evp.h>
#include <openssl/rand.h>
#include <stdlib.h>
#include <string.h>
*/
import "C"
import (
	"crypto/hmac"
	"crypto/sha256"
	"fmt"
	"unsafe"
)

func pbkdf2(password, salt []byte, iter, keyLen int) []byte {
	h := hmac.New(sha256.New, password)
	var dk []byte
	for block := 1; len(dk) < keyLen; block++ {
		h.Reset()
		h.Write(salt)
		h.Write([]byte{byte(block >> 24), byte(block >> 16), byte(block >> 8), byte(block)})
		u := h.Sum(nil)
		t := make([]byte, len(u))
		copy(t, u)
		for i := 1; i < iter; i++ {
			h.Reset()
			h.Write(u)
			u = h.Sum(nil)
			for j := range t { t[j] ^= u[j] }
		}
		dk = append(dk, t...)
	}
	return dk[:keyLen]
}

func main() {
	key := pbkdf2([]byte("race-passphrase-1"), []byte("RoLang ninja_crypt v1"), 100000, 32)
	msg := make([]byte, 1024)
	for i := 0; i < 64; i++ { copy(msg[i*16:], "0123456789abcdef") }
	var t int64
	nonce := make([]byte, 12)
	ct := make([]byte, 1100)
	pt := make([]byte, 1100)
	tag := make([]byte, 16)
	for i := 0; i < 3000; i++ {
		C.RAND_bytes((*C.uchar)(unsafe.Pointer(&nonce[0])), 12)
		ctx := C.EVP_CIPHER_CTX_new()
		var outl C.int
		C.EVP_EncryptInit_ex(ctx, C.EVP_chacha20_poly1305(), nil, nil, nil)
		C.EVP_CIPHER_CTX_ctrl(ctx, C.EVP_CTRL_AEAD_SET_IVLEN, 12, nil)
		C.EVP_EncryptInit_ex(ctx, nil, nil, (*C.uchar)(unsafe.Pointer(&key[0])), (*C.uchar)(unsafe.Pointer(&nonce[0])))
		C.EVP_EncryptUpdate(ctx, (*C.uchar)(unsafe.Pointer(&ct[0])), &outl, (*C.uchar)(unsafe.Pointer(&msg[0])), C.int(1024))
		clen := int(outl)
		C.EVP_EncryptFinal_ex(ctx, (*C.uchar)(unsafe.Pointer(&ct[clen])), &outl)
		clen += int(outl)
		C.EVP_CIPHER_CTX_ctrl(ctx, C.EVP_CTRL_AEAD_GET_TAG, 16, unsafe.Pointer(&tag[0]))
		C.EVP_CIPHER_CTX_free(ctx)
		ctx = C.EVP_CIPHER_CTX_new()
		C.EVP_DecryptInit_ex(ctx, C.EVP_chacha20_poly1305(), nil, nil, nil)
		C.EVP_CIPHER_CTX_ctrl(ctx, C.EVP_CTRL_AEAD_SET_IVLEN, 12, nil)
		C.EVP_DecryptInit_ex(ctx, nil, nil, (*C.uchar)(unsafe.Pointer(&key[0])), (*C.uchar)(unsafe.Pointer(&nonce[0])))
		C.EVP_DecryptUpdate(ctx, (*C.uchar)(unsafe.Pointer(&pt[0])), &outl, (*C.uchar)(unsafe.Pointer(&ct[0])), C.int(clen))
		plen := int(outl)
		C.EVP_CIPHER_CTX_ctrl(ctx, C.EVP_CTRL_AEAD_SET_TAG, 16, unsafe.Pointer(&tag[0]))
		if C.EVP_DecryptFinal_ex(ctx, (*C.uchar)(unsafe.Pointer(&pt[plen])), &outl) > 0 {
			plen += int(outl)
			t += int64(plen)
			if plen == 1024 {
				ok := true
				for j := 0; j < 1024; j++ { if pt[j] != msg[j] { ok = false; break } }
				if ok { t++ }
			}
		}
		C.EVP_CIPHER_CTX_free(ctx)
	}
	fmt.Printf("t=%d\n", t)
}
