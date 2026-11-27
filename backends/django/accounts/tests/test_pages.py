from django.test import TestCase
from django.urls import reverse

from accounts.models import User


class PageRenderTests(TestCase):
    def test_public_pages(self):
        for name in ("home", "accounts:login", "accounts:signup", "accounts:password_reset", "healthz"):
            self.assertEqual(self.client.get(reverse(name)).status_code, 200, name)

    def test_authenticated_pages(self):
        user = User.objects.create_user("a@example.com", "Sup3r-secret-pass", email_verified=True)
        self.client.force_login(user)
        for name in ("todos:list", "todos:create", "accounts:settings", "accounts:billing", "accounts:password_change"):
            self.assertEqual(self.client.get(reverse(name)).status_code, 200, name)
        self.assertRedirects(self.client.get(reverse("home")), reverse("todos:list"))
