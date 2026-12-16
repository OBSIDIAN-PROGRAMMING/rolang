import hashlib, os
from cryptography.hazmat.primitives.ciphers.aead import ChaCha20Poly1305
key = hashlib.pbkdf2_hmac("sha256", b"race-passphrase-1", b"RoLang ninja_crypt v1", 100000, 32)
msg = b"0123456789abcdef" * 64
aead = ChaCha20Poly1305(key)
t = 0
for _ in range(3000):
    n = os.urandom(12)
    c = aead.encrypt(n, msg, None)
    p = aead.decrypt(n, c, None)
    t += len(p)
    if p == msg:
        t += 1
print(f"t={t}")
