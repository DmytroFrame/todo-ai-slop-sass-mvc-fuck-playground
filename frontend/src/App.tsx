import { Route, Router } from "@solidjs/router";
import { QueryClient, QueryClientProvider } from "@tanstack/solid-query";
import { type Component, lazy } from "solid-js";

import { ApiError } from "~/api/errors";
import { GuestOnly, Layout, RequireAuth } from "~/components/Layout";

// Each page is its own chunk: the login screen doesn't download the task list, etc.
const LoginPage = lazy(() => import("~/features/auth/LoginPage"));
const SignupPage = lazy(() => import("~/features/auth/SignupPage"));
const ForgotPasswordPage = lazy(() => import("~/features/auth/ForgotPasswordPage"));
const ResetPasswordPage = lazy(() => import("~/features/auth/ResetPasswordPage"));
const VerifyEmailPage = lazy(() => import("~/features/auth/VerifyEmailPage"));
const TodosPage = lazy(() => import("~/features/todos/TodosPage"));
const PlansPage = lazy(() => import("~/features/account/PlansPage"));
const SettingsPage = lazy(() => import("~/features/account/SettingsPage"));
const AdminPage = lazy(() => import("~/features/admin/AdminPage"));
const NotFoundPage = lazy(() => import("~/features/NotFoundPage"));

export function createQueryClient(): QueryClient {
  return new QueryClient({
    defaultOptions: {
      queries: {
        staleTime: 15_000,
        refetchOnWindowFocus: true,
        // Client errors (4xx) won't fix themselves; only retry network/server failures.
        retry: (count, error) => count < 2 && !(error instanceof ApiError && error.status < 500),
      },
      mutations: { retry: false },
    },
  });
}

const guarded = (Page: Component, Guard: typeof RequireAuth) => () => (
  <Guard>
    <Page />
  </Guard>
);

export function App(props: { queryClient?: QueryClient }) {
  // eslint-disable-next-line solid/reactivity -- the client is created once per app instance
  const queryClient = props.queryClient ?? createQueryClient();
  return (
    <QueryClientProvider client={queryClient}>
      <Router root={Layout}>
        <Route path="/" component={guarded(TodosPage, RequireAuth)} />
        <Route path="/plans" component={guarded(PlansPage, RequireAuth)} />
        <Route path="/settings" component={guarded(SettingsPage, RequireAuth)} />
        <Route path="/admin" component={guarded(AdminPage, RequireAuth)} />
        <Route path="/login" component={guarded(LoginPage, GuestOnly)} />
        <Route path="/signup" component={guarded(SignupPage, GuestOnly)} />
        {/* Public pages; the API emails link to /reset-password and /verify-email. */}
        <Route path="/forgot-password" component={ForgotPasswordPage} />
        <Route path="/reset-password" component={ResetPasswordPage} />
        <Route path="/verify-email" component={VerifyEmailPage} />
        <Route path="*404" component={NotFoundPage} />
      </Router>
    </QueryClientProvider>
  );
}
