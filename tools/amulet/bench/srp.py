"""SRP-6a, the computer's side (RFC 5054's 3072-bit group, SHA-512), for the charm's ESP-IDF esp_srp.c."""
import hashlib
import secrets

N = int("""
FFFFFFFF FFFFFFFF C90FDAA2 2168C234 C4C6628B 80DC1CD1 29024E08 8A67CC74 020BBEA6 3B139B22 514A0879 8E3404DD
EF9519B3 CD3A431B 302B0A6D F25F1437 4FE1356D 6D51C245 E485B576 625E7EC6 F44C42E9 A637ED6B 0BFF5CB6 F406B7ED
EE386BFB 5A899FA5 AE9F2411 7C4B1FE6 49286651 ECE45B3D C2007CB8 A163BF05 98DA4836 1C55D39A 69163FA8 FD24CF5F
83655D23 DCA3AD96 1C62F356 208552BB 9ED52907 7096966D 670C354E 4ABC9804 F1746C08 CA18217C 32905E46 2E36CE3B
E39E772C 180E8603 9B2783A2 EC07A28F B5C55DF0 6F4C52C9 DE2BCBF6 95581718 3995497C EA956AE5 15D22618 98FA0510
15728E5A 8AAAC42D AD33170D 04507A33 A85521AB DF1CBA64 ECFB8504 58DBEF0A 8AEA7157 5D060C7D B3970F85 A6E1E4C7
ABF5AE8C DB0933D7 1E8C94E0 4A25619D CEE3D226 1AD2EE6B F12FFA06 D98A0864 D8760273 3EC86A64 521F2B18 177B200C
BBE11757 7A615D6C 770988C0 BAD946E2 08E24FA0 74E5AB31 43DB5BFC E0FD108E 4B82D120 A93AD2CA FFFFFFFF FFFFFFFF
""".replace(" ", "").replace("\n", ""), 16)
G = 5
PUBLIC_BYTES, SALT_BYTES, PROOF_BYTES = 384, 16, 64


def digest(*parts):
    return hashlib.sha512(b"".join(parts)).digest()


def number(data):
    return int.from_bytes(data, "big")


def padded(value):
    return value.to_bytes(PUBLIC_BYTES, "big")


def shortest(value):
    return value.to_bytes((value.bit_length() + 7) // 8, "big")


class Client:
    def __init__(self, user, password):
        self.user, self.password = user, password
        self.secret = secrets.randbits(256)
        self.public = padded(pow(G, self.secret, N))

    def prove(self, salt, theirs):
        """This side's proof that it knows the password, given the charm's salt and public key."""
        theirs = number(theirs)
        if theirs % N == 0:
            raise ValueError("Bad public key")
        x = number(digest(salt, digest(self.user, b":", self.password)))
        u = number(digest(self.public, padded(theirs)))
        k = number(digest(padded(N), padded(G)))
        shared = pow(theirs - k * pow(G, x, N), self.secret + u * x, N)
        self.key = digest(shortest(shared))
        group = bytes(a ^ b for a, b in zip(digest(padded(N)), digest(padded(G))))
        self.proof = digest(group, digest(self.user), salt, self.public, shortest(theirs), self.key)
        return self.proof

    def trusts(self, proof):
        """Whether the charm knows the password too."""
        return secrets.compare_digest(proof, digest(self.public, self.proof, self.key))
