// textgen.cpp - generators for fictional "hacker" output.
//
// Everything here is invented on the fly from small word lists and random
// numbers, so the screen never shows the same text twice.
#include <stdio.h>

#include "internal.h"

namespace hb {

#define N_OF(a) ((int)(sizeof(a) / sizeof((a)[0])))

static const char* const kFuncs[] = {
    "sys_inject", "kmem_map",   "aes_round", "sha512_blk", "rsa_modexp", "sel_bypass",
    "spawn_pty",  "dma_remap",  "tls_hshake", "key_sched", "hash_chain", "xor_stream",
    "binder_tap", "zyg_hook",   "decrypt",   "derive_key", "ecdh_mul",   "chacha_qr",
    "mmu_walk",   "irq_patch",  "vfs_mount", "nonce_gen",  "crc_fold",   "cipher_init"};
static const char* const kVars[] = {"ctx", "key", "iv",  "buf",  "blk", "st",   "sbox",
                                    "nonce", "tbl", "hdr", "mm", "pcb", "rk",   "mac",
                                    "seed", "acc", "pkt", "frm", "ptr", "lane", "q"};
static const char* const kTypes[] = {"uint64_t", "uint32_t", "uint8_t *", "size_t",
                                     "int",      "u128",     "void *",    "word_t"};
static const char* const kMods[] = {"crypt0", "kgsl",   "binder", "netd",   "vold",
                                    "selinux", "zram",  "ion",    "dmcrypt", "ufshcd",
                                    "msm_drm", "qseecom", "rmnet", "ipc_rtr", "tz_log"};
static const char* const kStatus[] = {
    "bypassing kernel ASLR",       "mapping shadow page tables", "injecting payload: zygote64",
    "patching syscall table",      "spoofing device certificate", "escalating privileges",
    "decrypting /data/vault.key",  "rerouting via 10.13.37.%d",   "cracking handshake 0x%02X",
    "dumping keystore blobs",      "silencing watchdog",          "hooking binder transactions",
    "forging attestation token",   "brute-forcing PIN space",     "extracting master key",
    "opening backdoor on :%d",     "seeding entropy pool",        "linking exploit chain"};
static const char* const kAsm[] = {"ldr", "str", "eor", "add", "lsl", "mov", "blr",
                                   "stp", "ldp", "cbz", "orr", "sub", "ror", "and"};

// Cuts a markup string so that at most `width` visible characters remain.
static int fit(char* s, int width) {
  int vis = 0, i = 0;
  for (; s[i]; ++i) {
    unsigned char c = (unsigned char)s[i];
    if (c >= 1 && c <= 7) continue;
    if (vis == width) break;
    ++vis;
  }
  s[i] = 0;
  return vis;
}

static void bar(char* out, int n, float frac) {
  int k = (int)(frac * n + 0.5f);
  for (int i = 0; i < n; ++i) out[i] = i < k ? '#' : '.';
  out[n] = 0;
}

static double g_ktime = 0.0;  // fake kernel timestamp, advances per log line

int gen_line(Rng* r, CodeState* cs, GenKind kind, int width, char* out, int cap) {
  out[0] = 0;
  switch (kind) {
    case GEN_LOG: {
      g_ktime += 0.0007 + r->unit() * 0.004;
      const int sec = (int)g_ktime, us = (int)((g_ktime - sec) * 1e6);
      const char* m = kMods[r->range(N_OF(kMods))];
      switch (r->range(5)) {
        case 0:
          snprintf(out, cap, M_DIM "[%5d.%06d] " M_GREEN "%s: mapped %d pages @ " M_TEAL "0x%08x", sec, us,
                   m, 1 + r->range(512), r->next());
          break;
        case 1:
          snprintf(out, cap, M_DIM "[%5d.%06d] " M_GREEN "%s: irq %d -> cpu%d " M_BRIGHT "ok", sec, us, m,
                   32 + r->range(200), r->range(8));
          break;
        case 2:
          snprintf(out, cap, M_DIM "[%5d.%06d] " M_GREEN "%s: key slot %d " M_LIME "LOADED", sec, us, m,
                   r->range(16));
          break;
        case 3:
          snprintf(out, cap, M_DIM "[%5d.%06d] " M_GREEN "%s: ctx %04x reset (err=%d)", sec, us, m,
                   r->next() & 0xffff, -r->range(40));
          break;
        default:
          snprintf(out, cap, M_DIM "[%5d.%06d] " M_GREEN "%s: dma 0x%08x+%x", sec, us, m, r->next(),
                   (r->next() & 0xfff0));
      }
      break;
    }
    case GEN_CALL:
      snprintf(out, cap, M_DIM "call " M_LIME "%s" M_GREEN "(" M_TEAL "0x%08x" M_GREEN ", %d, %s) " M_DIM
               "=> " M_BRIGHT "0x%x",
               kFuncs[r->range(N_OF(kFuncs))], r->next(), r->range(4096), kVars[r->range(N_OF(kVars))],
               r->range(2) ? 0 : (int)(r->next() & 0xff));
      break;
    case GEN_HEX: {
      unsigned char b[8];
      char asc[9];
      for (int i = 0; i < 8; ++i) {
        b[i] = (unsigned char)r->next();
        asc[i] = (b[i] >= 33 && b[i] < 127) ? (char)b[i] : '.';
      }
      asc[8] = 0;
      snprintf(out, cap, M_TEAL "%08x  " M_GREEN "%02x %02x %02x %02x %02x %02x %02x %02x  " M_DIM "|%s|",
               r->next() & 0xfffffff0u, b[0], b[1], b[2], b[3], b[4], b[5], b[6], b[7], asc);
      break;
    }
    case GEN_BIN: {
      int n = 0;
      for (int g = 0; g < 6 && n < cap - 12; ++g) {
        unsigned v = r->next() & 0xff;
        for (int i = 7; i >= 0; --i) out[n++] = (v >> i) & 1 ? '1' : '0';
        out[n++] = ' ';
      }
      out[n] = 0;
      break;
    }
    case GEN_CODE: {
      char ind[16];
      int d = clampi(cs->depth, 0, 3);
      for (int i = 0; i < d * 2; ++i) ind[i] = ' ';
      ind[d * 2] = 0;
      if (!cs->in_func) {
        snprintf(out, cap, M_LIME "static %s " M_BRIGHT "%s" M_GREEN "(%s*%s, size_t n) {",
                 kTypes[r->range(N_OF(kTypes))], kFuncs[r->range(N_OF(kFuncs))], "ctx_t ",
                 kVars[r->range(N_OF(kVars))]);
        cs->in_func = 1;
        cs->depth = 1;
        cs->lines_left = 4 + r->range(7);
        break;
      }
      if (cs->lines_left <= 0) {  // close the innermost block
        snprintf(out, cap, M_GREEN "%.*s}", (cs->depth - 1) * 2, "                ");
        if (--cs->depth <= 0) cs->in_func = 0;
        else cs->lines_left = 1 + r->range(3);
        break;
      }
      --cs->lines_left;
      const char* a = kVars[r->range(N_OF(kVars))];
      const char* b = kVars[r->range(N_OF(kVars))];
      switch (r->range(8)) {
        case 0:
          if (cs->depth < 3) {
            snprintf(out, cap, "%s" M_LIME "for" M_GREEN " (i = 0; i < " M_TEAL "0x%02x" M_GREEN "; ++i) {", ind,
                     16 + r->range(240));
            ++cs->depth;
            cs->lines_left = 1 + r->range(3);
            break;
          }  // fall through when nested too deep
        case 1:
          snprintf(out, cap, "%s%s[i] ^= %s[(%s >> %d) & " M_TEAL "0x%02x" M_GREEN "];", ind, a, b, a,
                   1 + r->range(30), r->next() & 0xff);
          break;
        case 2:
          if (cs->depth < 3) {
            snprintf(out, cap, "%s" M_LIME "if" M_GREEN " (%s->flags & " M_TEAL "0x%04x" M_GREEN ") {", ind, a,
                     r->next() & 0xffff);
            ++cs->depth;
            cs->lines_left = 1 + r->range(2);
            break;
          }
        case 3:
          snprintf(out, cap, "%s%s = rotl(%s, %d) + " M_TEAL "0x%08x" M_GREEN ";", ind, a, b, 1 + r->range(63),
                   r->next());
          break;
        case 4:
          snprintf(out, cap, "%s" M_LIME "%s" M_GREEN "(%s, %s, n);", ind, kFuncs[r->range(N_OF(kFuncs))], a,
                   b);
          break;
        case 5:
          snprintf(out, cap, "%s%s->st[%d] = bswap32(%s ^ " M_TEAL "0x%08x" M_GREEN ");", ind, a, r->range(16),
                   b, r->next());
          break;
        case 6:
          snprintf(out, cap, "%s" M_LIME "if" M_GREEN " (!memcmp(%s, \"\\x7f" "ELF\", 4)) " M_LIME "goto" M_GREEN
                   " pwn;", ind, a);
          break;
        default:
          snprintf(out, cap, "%s" M_LIME "return" M_GREEN " %s ^ " M_TEAL "0x%08x" M_GREEN ";", ind, a,
                   r->next());
      }
      break;
    }
    case GEN_CRYPTO: {
      char b[12];
      float fr = r->unit();
      bar(b, 10, fr);
      snprintf(out, cap, M_LIME "AES-256" M_GREEN " rnd %02d " M_DIM "| " M_TEAL "%08x%08x " M_DIM "| " M_GREEN
               "[%s] " M_BRIGHT "%3d%%",
               r->range(15), r->next(), r->next(), b, (int)(fr * 100));
      break;
    }
    case GEN_MAP:
      snprintf(out, cap, M_TEAL "%010x-%010x " M_GREEN "%s " M_DIM "/dev/%s", r->next(), r->next(),
               r->range(2) ? "r-xp" : "rw-p", kMods[r->range(N_OF(kMods))]);
      break;
    case GEN_STATUS: {
      char msg[64];
      snprintf(msg, sizeof msg, kStatus[r->range(N_OF(kStatus))], r->range(255), 1024 + r->range(60000));
      const char* tag = r->chance(0.12f) ? M_LIME "[RETRY]" : M_BRIGHT "[ OK ]";
      snprintf(out, cap, M_BRIGHT ">> " M_GREEN "%s... %s", msg, tag);
      break;
    }
    case GEN_TRACE:
      snprintf(out, cap, M_DIM "  #%02d pc " M_TEAL "%08x " M_GREEN "lib%s.so (" M_LIME "%s" M_GREEN "+%d)",
               r->range(24), r->next() & 0xfffffff, kMods[r->range(N_OF(kMods))], kFuncs[r->range(N_OF(kFuncs))],
               4 * r->range(400));
      break;
    case GEN_ASM:
    default:
      snprintf(out, cap, M_TEAL "%08x: " M_LIME "%-4s " M_GREEN "x%d, x%d, #" M_TEAL "0x%x", r->next() & 0xfffffc,
               kAsm[r->range(N_OF(kAsm))], r->range(31), r->range(31), r->next() & 0xfff);
      break;
  }
  return fit(out, width);
}

int gen_hex_pane(Rng* r, int width, char* out, int cap) {
  if (r->chance(0.08f)) {
    snprintf(out, cap, M_LIME "-- blk %04x --", r->next() & 0xffff);
  } else {
    snprintf(out, cap, M_DIM "%04x " M_GREEN "%02x%02x %02x%02x " M_TEAL "%02x%02x", r->next() & 0xffff,
             r->next() & 0xff, r->next() & 0xff, r->next() & 0xff, r->next() & 0xff, r->next() & 0xff,
             r->next() & 0xff);
  }
  return fit(out, width);
}

GenKind gen_pick(Rng* r, float k) {
  // Early: mostly readable status lines and logs. Later: dense code and data.
  float w[GEN_KIND_COUNT];
  w[GEN_LOG] = 3.0f - 1.5f * k;
  w[GEN_CALL] = 1.5f;
  w[GEN_HEX] = 0.4f + 2.6f * k;
  w[GEN_BIN] = 0.1f + 1.2f * k;
  w[GEN_CODE] = 1.0f + 3.0f * k;
  w[GEN_CRYPTO] = 0.3f + 1.2f * k;
  w[GEN_MAP] = 0.2f + 0.8f * k;
  w[GEN_STATUS] = 2.5f - 1.6f * k;
  w[GEN_TRACE] = 0.2f + 0.8f * k;
  w[GEN_ASM] = 0.3f + 1.4f * k;
  float total = 0;
  for (int i = 0; i < GEN_KIND_COUNT; ++i) total += w[i];
  float x = r->unit() * total;
  for (int i = 0; i < GEN_KIND_COUNT; ++i) {
    if (x < w[i]) return (GenKind)i;
    x -= w[i];
  }
  return GEN_CODE;
}

}  // namespace hb
