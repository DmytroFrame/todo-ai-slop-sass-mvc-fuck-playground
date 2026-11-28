// Every module's route table, in one list. Adding an area of the API means a module
// folder and a line here; every adapter picks it up.

import type { Container } from "../container";
import type { Route } from "../core/http/route";
import { accountRoutes } from "../modules/account/routes";
import { adminRoutes } from "../modules/admin/routes";
import { authRoutes } from "../modules/auth/routes";
import { sessionRoutes } from "../modules/sessions/routes";
import { todoRoutes } from "../modules/todos/routes";
import { literalFirst } from "./rules";

export function apiRoutes(c: Container): Route[] {
  return literalFirst([...accountRoutes(c), ...authRoutes(c), ...sessionRoutes(c), ...adminRoutes(c), ...todoRoutes(c)]);
}
