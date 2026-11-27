from django.urls import path

from . import views

app_name = "todos"

urlpatterns = [
    path("", views.todo_list, name="list"),
    path("add/", views.todo_quick_add, name="quick_add"),
    path("new/", views.todo_create, name="create"),
    path("<int:pk>/edit/", views.todo_edit, name="edit"),
    path("<int:pk>/toggle/", views.todo_toggle, name="toggle"),
    path("<int:pk>/delete/", views.todo_delete, name="delete"),
    path("clear-completed/", views.todo_clear_completed, name="clear_completed"),
]
