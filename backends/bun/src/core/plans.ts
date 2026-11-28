// Subscription plans and their limits (spec/README.md §4).

export interface Plan {
  code: "free" | "pro";
  name: string;
  price_monthly: number;
  max_todos: number | null;
  max_api_tokens: number;
  features: string[];
}

export const PLANS: readonly Plan[] = [
  {
    code: "free",
    name: "Free",
    price_monthly: 0,
    max_todos: 50,
    max_api_tokens: 1,
    features: ["Up to 50 tasks", "1 API token", "Priorities & due dates"],
  },
  {
    code: "pro",
    name: "Pro",
    price_monthly: 9,
    max_todos: null,
    max_api_tokens: 10,
    features: ["Unlimited tasks", "10 API tokens", "Priorities & due dates", "Priority support"],
  },
];

export const findPlan = (code: string) => PLANS.find((p) => p.code === code);

/** Unknown codes fall back to the free plan. */
export const planOf = (code: string): Plan => findPlan(code) ?? PLANS[0]!;
