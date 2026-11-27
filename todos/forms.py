from django import forms

from .models import Todo


class TodoForm(forms.ModelForm):
    class Meta:
        model = Todo
        fields = ["title", "notes", "priority", "due_date"]
        widgets = {
            "title": forms.TextInput(attrs={"placeholder": "What needs to be done?"}),
            "notes": forms.Textarea(attrs={"rows": 3}),
            "due_date": forms.DateInput(attrs={"type": "date"}, format="%Y-%m-%d"),
        }


class QuickAddForm(forms.ModelForm):
    class Meta:
        model = Todo
        fields = ["title"]
        widgets = {
            "title": forms.TextInput(
                attrs={"placeholder": "Add a task and press Enter…", "autofocus": True}
            )
        }
