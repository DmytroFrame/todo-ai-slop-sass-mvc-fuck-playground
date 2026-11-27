//! Subscription plans and their limits.

use serde_json::{Value, json};

pub struct Plan {
    pub code: &'static str,
    pub name: &'static str,
    pub price_monthly: u32,
    pub max_todos: Option<i64>,
    pub max_api_tokens: i64,
    pub features: &'static [&'static str],
}

pub const PLANS: &[Plan] = &[
    Plan {
        code: "free",
        name: "Free",
        price_monthly: 0,
        max_todos: Some(50),
        max_api_tokens: 1,
        features: &["Up to 50 tasks", "1 API token", "Priorities & due dates"],
    },
    Plan {
        code: "pro",
        name: "Pro",
        price_monthly: 9,
        max_todos: None,
        max_api_tokens: 10,
        features: &[
            "Unlimited tasks",
            "10 API tokens",
            "Priorities & due dates",
            "Priority support",
        ],
    },
];

pub fn find(code: &str) -> Option<&'static Plan> {
    PLANS.iter().find(|p| p.code == code)
}

/// Falls back to the free plan for unknown codes.
pub fn get(code: &str) -> &'static Plan {
    find(code).unwrap_or(&PLANS[0])
}

impl Plan {
    pub fn to_json(&self) -> Value {
        json!({
            "code": self.code,
            "name": self.name,
            "price_monthly": self.price_monthly,
            "max_todos": self.max_todos,
            "max_api_tokens": self.max_api_tokens,
            "features": self.features,
        })
    }
}
