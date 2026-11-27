from django.contrib import admin

from .models import Todo


@admin.register(Todo)
class TodoAdmin(admin.ModelAdmin):
    list_display = ["title", "owner", "priority", "due_date", "is_done", "created_at"]
    list_filter = ["is_done", "priority"]
    search_fields = ["title", "owner__email"]
    raw_id_fields = ["owner"]
