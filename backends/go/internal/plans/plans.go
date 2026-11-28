// Package plans defines the subscription plans and their limits (spec/README.md §4).
package plans

// Plan is the public Plan object (spec/api/openapi.yaml).
type Plan struct {
	Code         string   `json:"code"`
	Name         string   `json:"name"`
	PriceMonthly int      `json:"price_monthly"`
	MaxTodos     *int     `json:"max_todos"` // nil: unlimited
	MaxAPITokens int      `json:"max_api_tokens"`
	Features     []string `json:"features"`
}

func limit(n int) *int { return &n }

// All plans, in display order.
var All = []Plan{
	{
		Code: "free", Name: "Free", PriceMonthly: 0, MaxTodos: limit(50), MaxAPITokens: 1,
		Features: []string{"Up to 50 tasks", "1 API token", "Priorities & due dates"},
	},
	{
		Code: "pro", Name: "Pro", PriceMonthly: 9, MaxTodos: nil, MaxAPITokens: 10,
		Features: []string{"Unlimited tasks", "10 API tokens", "Priorities & due dates", "Priority support"},
	},
}

// Find returns the plan with this code.
func Find(code string) (*Plan, bool) {
	for i := range All {
		if All[i].Code == code {
			return &All[i], true
		}
	}
	return nil, false
}

// Of returns the plan with this code; unknown codes fall back to the free plan.
func Of(code string) *Plan {
	if p, ok := Find(code); ok {
		return p
	}
	return &All[0]
}
