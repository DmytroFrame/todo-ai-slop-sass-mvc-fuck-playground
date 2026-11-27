from django.conf import settings
from django.db import models
from django.utils import timezone


class TodoQuerySet(models.QuerySet):
    def for_user(self, user):
        return self.filter(owner=user)

    def active(self):
        return self.filter(is_done=False)

    def done(self):
        return self.filter(is_done=True)

    def overdue(self):
        return self.active().filter(due_date__lt=timezone.localdate())


class Todo(models.Model):
    class Priority(models.IntegerChoices):
        LOW = 1, "Low"
        MEDIUM = 2, "Medium"
        HIGH = 3, "High"

    owner = models.ForeignKey(
        settings.AUTH_USER_MODEL, on_delete=models.CASCADE, related_name="todos"
    )
    title = models.CharField(max_length=200)
    notes = models.TextField(blank=True)
    priority = models.PositiveSmallIntegerField(choices=Priority.choices, default=Priority.MEDIUM)
    due_date = models.DateField(null=True, blank=True)
    is_done = models.BooleanField(default=False)
    completed_at = models.DateTimeField(null=True, blank=True)
    created_at = models.DateTimeField(auto_now_add=True)
    updated_at = models.DateTimeField(auto_now=True)

    objects = TodoQuerySet.as_manager()

    class Meta:
        ordering = ["is_done", "-priority", models.F("due_date").asc(nulls_last=True), "-created_at"]
        indexes = [models.Index(fields=["owner", "is_done"])]

    def __str__(self):
        return self.title

    def set_done(self, done):
        self.is_done = done
        self.completed_at = timezone.now() if done else None

    @property
    def is_overdue(self):
        return not self.is_done and self.due_date is not None and self.due_date < timezone.localdate()

    def to_dict(self):
        return {
            "id": self.pk,
            "title": self.title,
            "notes": self.notes,
            "priority": self.get_priority_display().lower(),
            "due_date": self.due_date.isoformat() if self.due_date else None,
            "is_done": self.is_done,
            "completed_at": self.completed_at.isoformat() if self.completed_at else None,
            "created_at": self.created_at.isoformat(),
            "updated_at": self.updated_at.isoformat(),
        }
