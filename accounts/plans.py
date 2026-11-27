"""
Subscription plans and their limits.

Plans are switched manually for now (see accounts.views.billing).
A payment provider can be plugged in later without changing the limits API.
"""

from dataclasses import dataclass


@dataclass(frozen=True)
class Plan:
    code: str
    name: str
    price_monthly: int  # USD, informational only
    max_todos: int | None  # None means unlimited
    max_api_tokens: int
    features: tuple[str, ...]


FREE = "free"
PRO = "pro"

PLANS = {
    FREE: Plan(
        code=FREE,
        name="Free",
        price_monthly=0,
        max_todos=50,
        max_api_tokens=1,
        features=("Up to 50 tasks", "1 API token", "Priorities & due dates"),
    ),
    PRO: Plan(
        code=PRO,
        name="Pro",
        price_monthly=9,
        max_todos=None,
        max_api_tokens=10,
        features=("Unlimited tasks", "10 API tokens", "Priorities & due dates", "Priority support"),
    ),
}

PLAN_CHOICES = [(plan.code, plan.name) for plan in PLANS.values()]


def get_plan(code):
    return PLANS.get(code, PLANS[FREE])
