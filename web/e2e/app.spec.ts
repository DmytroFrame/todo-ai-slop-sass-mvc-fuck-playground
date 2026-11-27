import { expect, test } from "@playwright/test";

import { PASSWORD, addTask, emailToken, sessionCookie, signUpVerified, uniqueEmail } from "./helpers";

test.beforeEach(async ({ page }) => {
  // Tests assert English copy; the language switch has its own test.
  await page.addInitScript(() => {
    if (!localStorage.getItem("taskly.locale")) localStorage.setItem("taskly.locale", "en");
  });
});

test("sign up, confirm email and manage tasks", async ({ page }) => {
  const email = uniqueEmail();
  await page.goto("/signup");
  await page.getByLabel("Email").fill(email);
  await page.getByLabel("Password").fill("short");
  await page.getByRole("button", { name: "Sign up" }).click();
  await expect(page.getByText("Password must contain at least 8 characters.")).toBeVisible();

  await page.getByLabel("Password").fill(PASSWORD);
  await page.getByRole("button", { name: "Sign up" }).click();
  await expect(page.getByText(/Confirm your email to start adding tasks/)).toBeVisible();

  await page.goto(`/verify-email?token=${await emailToken("verify-email", email)}`);
  await page.getByRole("link", { name: "Go to my tasks" }).click();

  await addTask(page, "Buy milk");
  await addTask(page, "Write tests");
  await expect(page.getByTestId("todo")).toHaveCount(2);

  // Complete a task: it leaves "Active" and shows up under "Done".
  await page.getByRole("checkbox", { name: "Mark “Buy milk” as done" }).click();
  await expect(page.getByRole("button", { name: "Edit task: Buy milk" })).toBeHidden();
  await page.getByRole("button", { name: "Done", exact: true }).click();
  await expect(page).toHaveURL(/status=done/);
  await expect(page.getByRole("checkbox", { name: "Mark “Buy milk” as not done" })).toBeVisible();

  // Edit in the dialog.
  await page.getByRole("button", { name: "All", exact: true }).click();
  await page.getByRole("button", { name: "Edit task: Write tests" }).click();
  const dialog = page.getByRole("dialog", { name: "Edit task" });
  await dialog.getByLabel("Priority").selectOption("high");
  await dialog.getByLabel("Due date").fill("2030-01-01");
  await dialog.getByRole("button", { name: "Save" }).click();
  await expect(dialog).toBeHidden();
  const writeTests = page.getByTestId("todo").filter({ hasText: "Write tests" });
  await expect(writeTests.getByText("High")).toBeVisible();
  await expect(writeTests.getByText(/Due Jan 1/)).toBeVisible();

  // Search is reflected in the URL.
  await page.getByRole("searchbox", { name: "Search tasks" }).fill("write");
  await expect(page).toHaveURL(/q=write/);
  await expect(page.getByTestId("todo")).toHaveCount(1);

  await page.getByRole("button", { name: "Delete “Write tests”" }).click();
  await expect(page.getByText("No tasks match “write”.")).toBeVisible();
});

test("session lives in an httpOnly SameSite=Strict cookie and survives reloads", async ({ page }) => {
  await signUpVerified(page);

  const cookie = await sessionCookie(page);
  expect(cookie).toMatchObject({ httpOnly: true, sameSite: "Strict", path: "/api/v1/auth" });
  expect(await page.evaluate(() => document.cookie)).not.toContain("taskly_refresh");
  expect(await page.evaluate(() => JSON.stringify(localStorage))).not.toContain("rt_");

  await page.reload();
  await expect(page.getByPlaceholder("Add a task and press Enter…")).toBeVisible();

  // Without an access token the app silently restores the session from the cookie.
  await page.evaluate(() => localStorage.removeItem("taskly.access"));
  await page.reload();
  await expect(page.getByPlaceholder("Add a task and press Enter…")).toBeVisible();
  expect(await page.evaluate(() => localStorage.getItem("taskly.access"))).toBeTruthy();

  await page.getByRole("button", { name: "Log out" }).click();
  await expect(page).toHaveURL(/\/login$/);
  expect(await sessionCookie(page)).toBeUndefined();
  await page.reload();
  await expect(page.getByRole("heading", { name: "Welcome back" })).toBeVisible();
});

test("tabs refreshing at the same time don't trip refresh-token reuse detection", async ({
  page,
  context,
}) => {
  await signUpVerified(page);
  const second = await context.newPage();
  await second.goto("/");
  await expect(second.getByPlaceholder("Add a task and press Enter…")).toBeVisible();

  // Expire the access token for both tabs, then reload them together:
  // both refresh, the Web Lock serializes them, and the second reuses the first's token.
  await page.evaluate(() => {
    const expired = (s: string) => btoa(s).replace(/=+$/, "");
    localStorage.setItem("taskly.access", `${expired('{"alg":"HS256"}')}.${expired('{"exp":1}')}.x`);
  });
  await Promise.all([page.reload(), second.reload()]);
  await expect(page.getByPlaceholder("Add a task and press Enter…")).toBeVisible();
  await expect(second.getByPlaceholder("Add a task and press Enter…")).toBeVisible();

  // Had the cookie been replayed, the API would have revoked every session.
  await page.evaluate(() => localStorage.removeItem("taskly.access"));
  await page.reload();
  await expect(page.getByPlaceholder("Add a task and press Enter…")).toBeVisible();
});

test("protected pages redirect to login and come back after", async ({ page }) => {
  const email = await signUpVerified(page);
  await page.getByRole("button", { name: "Log out" }).click();

  await page.goto("/settings");
  await expect(page).toHaveURL(/\/login\?next=%2Fsettings/);
  await page.getByLabel("Email").fill(email);
  await page.getByLabel("Password").fill("wrong-password");
  await page.getByRole("button", { name: "Log in" }).click();
  await expect(page.getByText("Invalid email or password.")).toBeVisible();

  await page.getByLabel("Password").fill(PASSWORD);
  await page.getByRole("button", { name: "Log in" }).click();
  await expect(page).toHaveURL(/\/settings$/);
  await expect(page.getByRole("heading", { name: "Settings" })).toBeVisible();
});

test("API token is shown once and plans can be switched", async ({ page }) => {
  await signUpVerified(page);
  await page.getByRole("link", { name: "Settings" }).click();
  await page.getByLabel("Token name").fill("CLI");
  await page.getByRole("button", { name: "Create token" }).click();
  await expect(page.getByTestId("new-token")).toHaveText(/^tk_/);
  await expect(page.getByText("CLI", { exact: true })).toBeVisible();

  await page.getByRole("link", { name: "Plans" }).click();
  await page.getByRole("button", { name: "Switch to Pro" }).click();
  await expect(page.getByRole("button", { name: "Current plan" })).toBeVisible();
  await expect(page.getByText("You're now on the Pro plan.")).toBeVisible();
});

test("password reset from the email link", async ({ page }) => {
  const email = await signUpVerified(page);
  await page.getByRole("button", { name: "Log out" }).click();

  await page.getByRole("link", { name: "Forgot password?" }).click();
  await page.getByLabel("Email").fill(email);
  await page.getByRole("button", { name: "Send reset link" }).click();
  await expect(page.getByText(/reset link is on its way/)).toBeVisible();

  await page.goto(`/reset-password?token=${await emailToken("reset-password", email)}`);
  await page.getByLabel("New password").fill("An0ther-strong-pass");
  await page.getByRole("button", { name: "Set password" }).click();
  await expect(page.getByText(/Password updated/)).toBeVisible();

  await page.getByRole("link", { name: "Log in" }).click();
  await page.getByLabel("Email").fill(email);
  await page.getByLabel("Password").fill("An0ther-strong-pass");
  await page.getByRole("button", { name: "Log in" }).click();
  await expect(page.getByPlaceholder("Add a task and press Enter…")).toBeVisible();
});

test("switching to Ukrainian translates the interface", async ({ page }) => {
  await signUpVerified(page);
  await addTask(page, "Перша задача");
  await page.getByLabel("Language").selectOption("uk");
  await expect(page.getByRole("heading", { name: "Задачі" })).toBeVisible();
  await expect(page.getByText("1 задача")).toBeVisible();
  await expect(page.locator("html")).toHaveAttribute("lang", "uk");
  await page.reload();
  await expect(page.getByRole("heading", { name: "Задачі" })).toBeVisible();
});
