import json

from django.test import TestCase
from django.urls import reverse

from accounts.models import APIToken, User
from accounts.plans import FREE, PLANS
from todos.models import Todo

PASSWORD = "Sup3r-secret-pass"


class TodoAPITests(TestCase):
    def setUp(self):
        self.user = User.objects.create_user("alice@example.com", PASSWORD, email_verified=True)
        _, self.key = APIToken.issue(self.user, "tests")
        self.auth = {"HTTP_AUTHORIZATION": f"Bearer {self.key}"}
        self.list_url = reverse("api:todos")

    def post(self, url, data, **extra):
        return self.client.post(url, json.dumps(data), content_type="application/json", **self.auth, **extra)

    def patch(self, url, data):
        return self.client.patch(url, json.dumps(data), content_type="application/json", **self.auth)

    def test_requires_token(self):
        self.assertEqual(self.client.get(self.list_url).status_code, 401)
        response = self.client.get(self.list_url, HTTP_AUTHORIZATION="Bearer tk_wrong")
        self.assertEqual(response.status_code, 401)

    def test_unverified_user_is_forbidden(self):
        self.user.email_verified = False
        self.user.save()
        self.assertEqual(self.client.get(self.list_url, **self.auth).status_code, 403)

    def test_create_list_get_update_delete(self):
        response = self.post(self.list_url, {"title": "Write API", "priority": "high", "due_date": "2030-01-01"})
        self.assertEqual(response.status_code, 201, response.content)
        todo = response.json()
        self.assertEqual((todo["priority"], todo["due_date"]), ("high", "2030-01-01"))

        response = self.client.get(self.list_url, **self.auth)
        self.assertEqual(response.json()["count"], 1)

        detail = reverse("api:todo_detail", args=[todo["id"]])
        response = self.patch(detail, {"is_done": True})
        self.assertEqual(response.status_code, 200, response.content)
        body = response.json()
        self.assertTrue(body["is_done"])
        self.assertIsNotNone(body["completed_at"])
        # PATCH keeps fields that weren't sent.
        self.assertEqual((body["title"], body["priority"]), ("Write API", "high"))

        response = self.client.get(self.list_url + "?status=done", **self.auth)
        self.assertEqual(response.json()["count"], 1)

        response = self.client.delete(detail, **self.auth)
        self.assertEqual(response.status_code, 204)
        self.assertFalse(Todo.objects.exists())

    def test_validation_errors(self):
        self.assertEqual(self.post(self.list_url, {"title": ""}).status_code, 400)
        self.assertEqual(self.post(self.list_url, {"title": "x", "priority": "urgent"}).status_code, 400)
        self.assertEqual(self.post(self.list_url, {"title": "x", "owner": 5}).status_code, 400)
        response = self.client.post(self.list_url, "not json", content_type="application/json", **self.auth)
        self.assertEqual(response.status_code, 400)

    def test_cannot_access_other_users_todo(self):
        other = User.objects.create_user("bob@example.com", PASSWORD, email_verified=True)
        todo = Todo.objects.create(owner=other, title="Private")
        detail = reverse("api:todo_detail", args=[todo.pk])
        self.assertEqual(self.client.get(detail, **self.auth).status_code, 404)
        self.assertEqual(self.client.delete(detail, **self.auth).status_code, 404)

    def test_plan_limit(self):
        limit = PLANS[FREE].max_todos
        Todo.objects.bulk_create(Todo(owner=self.user, title=f"t{i}") for i in range(limit))
        response = self.post(self.list_url, {"title": "over"})
        self.assertEqual(response.status_code, 403)
        self.assertEqual(response.json()["code"], "plan_limit_reached")

    def test_method_not_allowed(self):
        response = self.client.put(self.list_url, **self.auth)
        self.assertEqual(response.status_code, 405)

    def test_pagination(self):
        Todo.objects.bulk_create(Todo(owner=self.user, title=f"t{i}") for i in range(5))
        body = self.client.get(self.list_url + "?limit=2&offset=4", **self.auth).json()
        self.assertEqual((body["count"], len(body["results"])), (5, 1))
