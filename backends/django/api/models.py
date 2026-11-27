"""
ORM models over the shared schema (spec/db/schema.md).

managed = False: Django never creates or alters these tables; the migrations in
spec/db/migrations are the only source of the schema. Foreign keys use
DO_NOTHING because the database itself cascades deletes.
"""

from django.db import models
from django.utils import timezone


class User(models.Model):
    id = models.BigAutoField(primary_key=True)
    email = models.TextField(unique=True)
    password_hash = models.TextField()
    full_name = models.TextField(default="")
    email_verified = models.BooleanField(default=False)
    plan = models.TextField(default="free")
    is_admin = models.BooleanField(default=False)
    is_active = models.BooleanField(default=True)
    created_at = models.DateTimeField(default=timezone.now)
    last_login_at = models.DateTimeField(null=True)

    class Meta:
        managed = False
        db_table = "users"


class Session(models.Model):
    id = models.BigAutoField(primary_key=True)
    user = models.ForeignKey(User, models.DO_NOTHING, related_name="sessions")
    refresh_token_hash = models.CharField(max_length=64, unique=True)
    previous_refresh_token_hash = models.CharField(max_length=64, null=True)
    user_agent = models.TextField(default="")
    ip = models.TextField(default="")
    created_at = models.DateTimeField(default=timezone.now)
    last_used_at = models.DateTimeField(default=timezone.now)

    class Meta:
        managed = False
        db_table = "sessions"


class ApiToken(models.Model):
    id = models.BigAutoField(primary_key=True)
    user = models.ForeignKey(User, models.DO_NOTHING, related_name="api_tokens")
    name = models.TextField()
    key_hash = models.CharField(max_length=64, unique=True)
    key_prefix = models.TextField()
    created_at = models.DateTimeField(default=timezone.now)
    last_used_at = models.DateTimeField(null=True)

    class Meta:
        managed = False
        db_table = "api_tokens"


class EmailToken(models.Model):
    VERIFY = "verify_email"
    RESET = "password_reset"

    id = models.BigAutoField(primary_key=True)
    user = models.ForeignKey(User, models.DO_NOTHING, related_name="email_tokens")
    purpose = models.TextField()
    token_hash = models.CharField(max_length=64, unique=True)
    expires_at = models.DateTimeField()
    used_at = models.DateTimeField(null=True)
    created_at = models.DateTimeField(default=timezone.now)

    class Meta:
        managed = False
        db_table = "email_tokens"


class Todo(models.Model):
    PRIORITIES = {1: "low", 2: "medium", 3: "high"}

    id = models.BigAutoField(primary_key=True)
    owner = models.ForeignKey(User, models.DO_NOTHING, related_name="todos")
    title = models.TextField()
    notes = models.TextField(default="")
    priority = models.SmallIntegerField(default=2)
    due_date = models.DateField(null=True)
    is_done = models.BooleanField(default=False)
    completed_at = models.DateTimeField(null=True)
    created_at = models.DateTimeField(default=timezone.now)
    updated_at = models.DateTimeField(default=timezone.now)

    class Meta:
        managed = False
        db_table = "todos"
