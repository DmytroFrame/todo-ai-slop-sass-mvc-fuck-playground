from django.core.management.base import BaseCommand, CommandError

from api.migrator import MigrationError, migrate


class Command(BaseCommand):
    help = "Apply the shared migrations from spec/db/migrations."

    def handle(self, *args, **options):
        try:
            migrate(log=lambda line: self.stderr.write(line))
        except MigrationError as e:
            raise CommandError(str(e)) from None
