import re

from django.core import mail
from django.test import TestCase
from django.urls import reverse

from accounts.models import APIToken, User
from accounts.plans import PRO

PASSWORD = "Sup3r-secret-pass"


def extract_link(body):
    return re.search(r"https?://\S+", body).group(0).split("localhost:8000", 1)[1]


class SignupAndVerificationTests(TestCase):
    def signup(self, email="Alice@Example.com"):
        return self.client.post(
            reverse("accounts:signup"),
            {"full_name": "Alice", "email": email, "password1": PASSWORD, "password2": PASSWORD},
        )

    def test_signup_creates_unverified_user_and_sends_email(self):
        response = self.signup()
        self.assertRedirects(response, reverse("accounts:verify_pending"))
        user = User.objects.get()
        self.assertEqual(user.email, "alice@example.com")
        self.assertFalse(user.email_verified)
        self.assertEqual(len(mail.outbox), 1)

    def test_duplicate_email_is_rejected_case_insensitively(self):
        User.objects.create_user("alice@example.com", PASSWORD)
        response = self.signup("ALICE@example.com")
        self.assertEqual(response.status_code, 200)
        self.assertEqual(User.objects.count(), 1)

    def test_unverified_user_is_redirected_from_app(self):
        self.signup()
        response = self.client.get(reverse("todos:list"))
        self.assertRedirects(response, reverse("accounts:verify_pending"))

    def test_verification_link_confirms_email_once(self):
        self.signup()
        link = extract_link(mail.outbox[0].body)
        response = self.client.get(link)
        self.assertRedirects(response, reverse("todos:list"))
        self.assertTrue(User.objects.get().email_verified)
        # Second use of the same link is harmless.
        response = self.client.get(link)
        self.assertRedirects(response, reverse("todos:list"))

    def test_invalid_verification_link(self):
        user = User.objects.create_user("bob@example.com", PASSWORD)
        response = self.client.get(
            reverse("accounts:verify_email", kwargs={"uidb64": "MQ", "token": "bad-token"})
        )
        self.assertEqual(response.status_code, 400)
        user.refresh_from_db()
        self.assertFalse(user.email_verified)

    def test_resend_is_rate_limited(self):
        self.signup()
        self.client.post(reverse("accounts:verify_pending"))
        self.assertEqual(len(mail.outbox), 1)


class LoginAndPasswordTests(TestCase):
    def setUp(self):
        self.user = User.objects.create_user("carol@example.com", PASSWORD, email_verified=True)

    def test_login_with_email_case_insensitive(self):
        response = self.client.post(
            reverse("accounts:login"), {"username": "CAROL@example.com", "password": PASSWORD}
        )
        self.assertRedirects(response, reverse("todos:list"))

    def test_login_wrong_password(self):
        response = self.client.post(
            reverse("accounts:login"), {"username": "carol@example.com", "password": "nope"}
        )
        self.assertEqual(response.status_code, 200)
        self.assertNotIn("_auth_user_id", self.client.session)

    def test_password_reset_flow_also_verifies_email(self):
        self.user.email_verified = False
        self.user.save()
        self.client.post(reverse("accounts:password_reset"), {"email": "carol@example.com"})
        self.assertEqual(len(mail.outbox), 1)

        link = extract_link(mail.outbox[0].body)
        response = self.client.get(link, follow=True)  # Django swaps token for session marker
        new_password = "An0ther-strong-pass"
        response = self.client.post(
            response.redirect_chain[-1][0],
            {"new_password1": new_password, "new_password2": new_password},
        )
        self.assertRedirects(response, reverse("accounts:password_reset_complete"))
        self.user.refresh_from_db()
        self.assertTrue(self.user.check_password(new_password))
        self.assertTrue(self.user.email_verified)

    def test_password_reset_unknown_email_does_not_leak(self):
        response = self.client.post(reverse("accounts:password_reset"), {"email": "x@example.com"})
        self.assertRedirects(response, reverse("accounts:password_reset_done"))
        self.assertEqual(len(mail.outbox), 0)


class SettingsTests(TestCase):
    def setUp(self):
        self.user = User.objects.create_user("dave@example.com", PASSWORD, email_verified=True)
        self.client.force_login(self.user)

    def test_create_and_revoke_token(self):
        response = self.client.post(reverse("accounts:token_create"), {"name": "CLI"}, follow=True)
        token = APIToken.objects.get()
        raw_key = response.context["new_token"]
        self.assertTrue(raw_key.startswith("tk_"))
        self.assertNotEqual(token.key_hash, raw_key)
        self.assertEqual(APIToken.authenticate(raw_key), self.user)

        self.client.post(reverse("accounts:token_revoke", args=[token.pk]))
        self.assertFalse(APIToken.objects.exists())

    def test_token_limit_by_plan(self):
        self.client.post(reverse("accounts:token_create"), {"name": "one"})
        self.client.post(reverse("accounts:token_create"), {"name": "two"})
        self.assertEqual(APIToken.objects.count(), 1)

        self.user.plan = PRO
        self.user.save()
        self.client.post(reverse("accounts:token_create"), {"name": "two"})
        self.assertEqual(APIToken.objects.count(), 2)

    def test_cannot_revoke_someone_elses_token(self):
        other = User.objects.create_user("eve@example.com", PASSWORD)
        token, _ = APIToken.issue(other, "theirs")
        response = self.client.post(reverse("accounts:token_revoke", args=[token.pk]))
        self.assertEqual(response.status_code, 404)

    def test_switch_plan(self):
        self.client.post(reverse("accounts:billing"), {"plan": PRO})
        self.user.refresh_from_db()
        self.assertEqual(self.user.plan, PRO)

    def test_delete_account_requires_password(self):
        self.client.post(reverse("accounts:delete_account"), {"password": "wrong"})
        self.assertTrue(User.objects.filter(pk=self.user.pk).exists())
        self.client.post(reverse("accounts:delete_account"), {"password": PASSWORD})
        self.assertFalse(User.objects.filter(pk=self.user.pk).exists())
