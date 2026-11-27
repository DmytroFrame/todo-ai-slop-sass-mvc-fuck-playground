from django.core.management.base import BaseCommand, CommandError

from api.models import User


class Command(BaseCommand):
    help = "Grant admin rights to an existing user (spec/README.md §7)."

    def add_arguments(self, parser):
        parser.add_argument("email")

    def handle(self, *args, email, **options):
        email = email.strip().lower()
        if not User.objects.filter(email=email).update(is_admin=True):
            raise CommandError(f"no user with email {email}")
        self.stdout.write(f"{email} is now an admin")
