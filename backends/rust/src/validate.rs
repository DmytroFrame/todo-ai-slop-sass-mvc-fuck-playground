//! Input validation shared by handlers (same rules as the C and Django apps).

const COMMON_PASSWORDS: &[&str] = &[
    "password",
    "password1",
    "password123",
    "12345678",
    "123456789",
    "1234567890",
    "qwerty123",
    "qwertyuiop",
    "iloveyou",
    "11111111",
    "abc12345",
    "letmein1",
    "welcome1",
    "admin123",
    "passw0rd",
    "sunshine",
    "football",
    "baseball",
];

const INVALID_EMAIL: &str = "Enter a valid email address.";

/// Returns the normalized (trimmed, lowercased) address.
pub fn email(raw: &str) -> Result<String, &'static str> {
    let email = raw.trim().to_lowercase();
    if email.len() < 3 || email.len() > 254 {
        return Err(INVALID_EMAIL);
    }
    let Some((local, domain)) = email.split_once('@') else {
        return Err(INVALID_EMAIL);
    };
    if local.is_empty() || domain.contains('@') || domain.contains("..") {
        return Err(INVALID_EMAIL);
    }
    match domain.rfind('.') {
        Some(dot) if dot > 0 && dot + 1 < domain.len() => {}
        _ => return Err(INVALID_EMAIL),
    }
    if email
        .chars()
        .any(|c| c.is_control() || c.is_whitespace() || "<>()[]\\,;:\"".contains(c))
    {
        return Err(INVALID_EMAIL);
    }
    Ok(email)
}

pub fn password(password: &str, email: Option<&str>) -> Result<(), &'static str> {
    if password.len() < 8 {
        return Err("Password must contain at least 8 characters.");
    }
    if password.len() > 1024 {
        return Err("Password is too long.");
    }
    if password.chars().all(|c| c.is_ascii_digit()) {
        return Err("Password can't be entirely numeric.");
    }
    if COMMON_PASSWORDS.iter().any(|p| p.eq_ignore_ascii_case(password)) {
        return Err("This password is too common.");
    }
    if let Some(email) = email {
        let local = email.split('@').next().unwrap_or(email).to_lowercase();
        let lower = password.to_lowercase();
        if (local.len() >= 4 && lower.contains(&local)) || lower == email.to_lowercase() {
            return Err("Password is too similar to the email address.");
        }
    }
    Ok(())
}

/// Strict `YYYY-MM-DD` with a real calendar date.
pub fn date(s: &str) -> bool {
    let b = s.as_bytes();
    if b.len() != 10 || b[4] != b'-' || b[7] != b'-' {
        return false;
    }
    if !b
        .iter()
        .enumerate()
        .all(|(i, c)| i == 4 || i == 7 || c.is_ascii_digit())
    {
        return false;
    }
    let (Ok(y), Ok(m), Ok(d)) = (s[0..4].parse::<u32>(), s[5..7].parse::<u32>(), s[8..10].parse::<u32>()) else {
        return false;
    };
    let leap = (y % 4 == 0 && y % 100 != 0) || y % 400 == 0;
    let max = match m {
        1 | 3 | 5 | 7 | 8 | 10 | 12 => 31,
        4 | 6 | 9 | 11 => 30,
        2 if leap => 29,
        2 => 28,
        _ => return false,
    };
    y >= 1 && (1..=max).contains(&d)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn emails() {
        assert_eq!(email("  Alice@Example.COM ").unwrap(), "alice@example.com");
        for bad in [
            "no-at-sign",
            "a@b",
            "a b@example.com",
            "a@@example.com",
            "@example.com",
            "a@example..com",
            "a@.com",
        ] {
            assert!(email(bad).is_err(), "{bad}");
        }
    }

    #[test]
    fn passwords() {
        assert!(password("short", None).is_err());
        assert!(password("1234567890", None).is_err());
        assert!(password("PassWord", None).is_err());
        assert!(password("xxalicexx99", Some("alice@example.com")).is_err());
        assert!(password("Sup3r-secret-pass", Some("alice@example.com")).is_ok());
    }

    #[test]
    fn dates() {
        assert!(date("2024-02-29"));
        for bad in [
            "2023-02-29",
            "2024-13-01",
            "2024-1-01",
            "abcd-ef-gh",
            "2024-00-10",
            "0000-01-01",
        ] {
            assert!(!date(bad), "{bad}");
        }
    }
}
