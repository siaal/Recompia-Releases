// SPDX-License-Identifier: GPL-3.0-or-later
//! The token the launcher rates mods with (ratings.rs): given at build time in `RECOMPIA_RATINGS_TOKEN` (the release workflow passes
//! the repository secret), kept in the binary only masked, so it is not a plain string anyone finds by searching the file. That is a
//! hurdle, not a secret: anyone can take it from the binary, so it must be a token limited to the hub repository's issues, whose
//! worst use is junk issues there. A build without it has no ratings (`get` is None; the page says so). It is never logged or shown.

/// The token as the build got it. Read only in the consts below, so the plain text never reaches the binary.
const RAW: Option<&str> = option_env!("RECOMPIA_RATINGS_TOKEN");
const LEN: usize = match RAW {
    Some(s) => s.len(),
    None => 0,
};
const KEY: [u8; 16] = [0x5a, 0xc3, 0x17, 0x9e, 0x2b, 0x64, 0xf1, 0x08, 0xb7, 0x4d, 0x93, 0x3e, 0xe2, 0x76, 0x0c, 0xa9];

/// One byte of the mask: the key, stirred by the place, so a run of equal characters does not show.
const fn mask(b: u8, i: usize) -> u8 {
    b ^ KEY[i % KEY.len()] ^ (i as u8).wrapping_mul(0x3b)
}

const fn masked() -> [u8; LEN] {
    let mut out = [0u8; LEN];
    if let Some(s) = RAW {
        let b = s.as_bytes();
        let mut i = 0;
        while i < b.len() {
            out[i] = mask(b[i], i);
            i += 1;
        }
    }
    out
}

static MASKED: [u8; LEN] = masked();

/// The token from its masked bytes; None for none (a build without it) or one that is not plain text.
fn unmask(m: &[u8]) -> Option<String> {
    let plain: Vec<u8> = m.iter().enumerate().map(|(i, b)| mask(*b, i)).collect();
    String::from_utf8(plain).ok().map(|s| s.trim().to_string()).filter(|s| !s.is_empty() && s.is_ascii())
}

/// The token this build has, None when it was built without one.
pub fn get() -> Option<String> {
    unmask(&MASKED)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn a_masked_token_comes_back_and_none_is_none() {
        let token = "github_pat_0123456789abcdefABCDEF_zz";
        let m: Vec<u8> = token.bytes().enumerate().map(|(i, b)| mask(b, i)).collect();
        assert_ne!(m, token.as_bytes(), "masked bytes are not the token");
        assert!(!m.windows(6).any(|w| w == b"github"), "nor hold a piece of it");
        assert_eq!(unmask(&m).as_deref(), Some(token));
        assert_eq!(unmask(&[]), None, "a build without a token has no ratings");
        assert_eq!(get().is_some(), !MASKED.is_empty(), "a build has ratings when it was given a token");
    }
}
