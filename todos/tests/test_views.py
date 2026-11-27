from datetime import timedelta

from django.test import TestCase
from django.urls import reverse
from django.utils import timezone

from accounts.models import User
from accounts.plans import PLANS, FREE
from todos.models import Todo

PASSWORD = "Sup3r-secret-pass"


class TodoViewTests(TestCase):
    def setUp(self):
        self.user = User.objects.create_user("alice@example.com", PASSWORD, email_verified=True)
        self.other = User.objects.create_user("bob@example.com", PASSWORD, email_verified=True)
        self.client.force_login(self.user)

    def test_anonymous_is_redirected_to_login(self):
        self.client.logout()
        response = self.client.get(reverse("todos:list"))
        self.assertRedirects(response, f"{reverse('accounts:login')}?next={reverse('todos:list')}")

    def test_quick_add_and_list(self):
        self.client.post(reverse("todos:quick_add"), {"title": "Buy milk"})
        todo = Todo.objects.get()
        self.assertEqual(todo.owner, self.user)
        response = self.client.get(reverse("todos:list"))
        self.assertContains(response, "Buy milk")

    def test_list_shows_only_own_todos(self):
        Todo.objects.create(owner=self.other, title="Secret plan")
        response = self.client.get(reverse("todos:list") + "?status=all")
        self.assertNotContains(response, "Secret plan")

    def test_cannot_touch_other_users_todo(self):
        todo = Todo.objects.create(owner=self.other, title="Not yours")
        for name in ("todos:toggle", "todos:delete"):
            self.assertEqual(self.client.post(reverse(name, args=[todo.pk])).status_code, 404)
        self.assertEqual(self.client.get(reverse("todos:edit", args=[todo.pk])).status_code, 404)

    def test_toggle_sets_completed_at(self):
        todo = Todo.objects.create(owner=self.user, title="Task")
        self.client.post(reverse("todos:toggle", args=[todo.pk]))
        todo.refresh_from_db()
        self.assertTrue(todo.is_done)
        self.assertIsNotNone(todo.completed_at)
        self.client.post(reverse("todos:toggle", args=[todo.pk]))
        todo.refresh_from_db()
        self.assertFalse(todo.is_done)
        self.assertIsNone(todo.completed_at)

    def test_toggle_ignores_external_next_url(self):
        todo = Todo.objects.create(owner=self.user, title="Task")
        response = self.client.post(
            reverse("todos:toggle", args=[todo.pk]), {"next": "https://evil.example.com/"}
        )
        self.assertRedirects(response, reverse("todos:list"))

    def test_edit(self):
        todo = Todo.objects.create(owner=self.user, title="Old")
        due = timezone.localdate() + timedelta(days=3)
        self.client.post(
            reverse("todos:edit", args=[todo.pk]),
            {"title": "New", "notes": "n", "priority": 3, "due_date": due.isoformat()},
        )
        todo.refresh_from_db()
        self.assertEqual((todo.title, todo.priority, todo.due_date), ("New", 3, due))

    def test_filters_and_search(self):
        Todo.objects.create(owner=self.user, title="Open task")
        Todo.objects.create(owner=self.user, title="Closed task", is_done=True)
        Todo.objects.create(
            owner=self.user, title="Late task", due_date=timezone.localdate() - timedelta(days=1)
        )
        response = self.client.get(reverse("todos:list") + "?status=done")
        self.assertContains(response, "Closed task")
        self.assertNotContains(response, "Open task")

        response = self.client.get(reverse("todos:list") + "?status=overdue")
        self.assertContains(response, "Late task")
        self.assertNotContains(response, "Open task")

        response = self.client.get(reverse("todos:list") + "?status=all&q=closed")
        self.assertContains(response, "Closed task")
        self.assertNotContains(response, "Open task")

    def test_clear_completed(self):
        Todo.objects.create(owner=self.user, title="a", is_done=True)
        Todo.objects.create(owner=self.user, title="b")
        Todo.objects.create(owner=self.other, title="c", is_done=True)
        self.client.post(reverse("todos:clear_completed"))
        self.assertEqual(list(Todo.objects.values_list("title", flat=True).order_by("title")), ["b", "c"])

    def test_free_plan_limit(self):
        limit = PLANS[FREE].max_todos
        Todo.objects.bulk_create(Todo(owner=self.user, title=f"t{i}") for i in range(limit))
        self.client.post(reverse("todos:quick_add"), {"title": "one too many"})
        self.assertEqual(Todo.objects.filter(owner=self.user).count(), limit)
        response = self.client.get(reverse("todos:create"))
        self.assertRedirects(response, reverse("todos:list"))
