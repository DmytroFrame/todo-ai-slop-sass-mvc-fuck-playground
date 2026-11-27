import { execFileSync } from "node:child_process";
import { readFileSync } from "node:fs";

import { type Page, expect } from "@playwright/test";

export const PASSWORD = "Sup3r-secret-pass";

let counter = 0;
export function uniqueEmail(): string {
  counter += 1;
  return `e2e-${Date.now()}-${process.pid}-${counter}@example.com`;
}

/** Newest `/<kind>?token=…` link mailed to `email`, read from the backend's console log. */
export async function emailToken(kind: "verify-email" | "reset-password", email: string): Promise<string> {
  const logPath = process.env.BACKEND_LOG;
  if (!logPath) throw new Error("BACKEND_LOG must point to the backend's console output");
  const escaped = email.replace(/[.*+?^${}()|[\]\\]/g, "\\$&");
  const pattern = new RegExp(`To: <${escaped}>[\\s\\S]*?/${kind}\\?token=([A-Za-z0-9_-]+)`, "g");
  let token: string | undefined;
  await expect
    .poll(() => {
      const matches = [...readFileSync(logPath, "utf8").matchAll(pattern)];
      token = matches.at(-1)?.[1];
      return token;
    })
    .toBeTruthy();
  return token!;
}

/** Sign up through the UI and confirm the email; ends on the task list. */
export async function signUpVerified(page: Page, email = uniqueEmail()): Promise<string> {
  await page.goto("/signup");
  await page.getByLabel("Email").fill(email);
  await page.getByLabel("Password").fill(PASSWORD);
  await page.getByRole("button", { name: "Sign up" }).click();
  await expect(page.getByRole("heading", { name: "Tasks" })).toBeVisible();

  await page.goto(`/verify-email?token=${await emailToken("verify-email", email)}`);
  await expect(page.getByText("Your email is confirmed.")).toBeVisible();
  await page.getByRole("link", { name: "Go to my tasks" }).click();
  await expect(page.getByPlaceholder("Add a task and press Enter…")).toBeVisible();
  return email;
}

export async function addTask(page: Page, title: string): Promise<void> {
  const input = page.getByPlaceholder("Add a task and press Enter…");
  await input.fill(title);
  await input.press("Enter");
  await expect(page.getByRole("button", { name: `Edit task: ${title}` })).toBeVisible();
}

export async function sessionCookie(page: Page) {
  return (await page.context().cookies()).find((c) => c.name === "taskly_refresh" && c.value !== "");
}

/** Grant admin rights through the backend's standard CLI (`make-admin`, spec/README.md §7). */
export function makeAdmin(email: string): void {
  const cmd = process.env.BACKEND_CMD;
  if (!cmd) throw new Error("BACKEND_CMD must point to the backend executable");
  execFileSync(cmd, ["make-admin", email], { stdio: "pipe" });
}
