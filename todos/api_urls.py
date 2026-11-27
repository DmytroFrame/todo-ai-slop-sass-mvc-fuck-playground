from django.urls import path

from . import api

app_name = "api"

urlpatterns = [
    path("todos/", api.todo_collection, name="todos"),
    path("todos/<int:pk>/", api.todo_detail, name="todo_detail"),
]
