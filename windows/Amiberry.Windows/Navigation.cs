using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Automation;
using Microsoft.UI.Xaml.Controls;

namespace Amiberry.Windows;

public sealed partial class MainWindow
{
    private const string CategoryPrefix = "category:";
    private string? Category => currentPage.StartsWith(CategoryPrefix, StringComparison.Ordinal) ? currentPage[CategoryPrefix.Length..] : null;
    private string appGroup = "";
    private Dictionary<string, NavPage> appPages = [];
    private bool InAppSettings => appPages.ContainsKey(currentPage);
    private (string Name, int Count)[] categories = [];
    private int machineCount;

    private sealed record NavPage(string Id, string Title, string Glyph, string Color);

    private static readonly NavPage[] MediaPages =
    [
        new("recent", "Recent", "\uE81C", "Teal"),
        new("floppies", "Floppy Disks", "\uE74E", "Blue"),
        new("cds", "CDs", "\uE958", "Purple"),
        new("whdload", "WHDLoad", "\uE7B8", "Orange")
    ];
    private static readonly NavPage RomsPage = new("roms", "Kickstart ROMs", "\uE965", "Green");
    private static readonly NavPage[] EditorPages =
    [
        new("overview", "Overview", "\uE977", "Blue"),
        new("hardware", "Hardware", "\uE90F", "Orange"),
        new("display", "Display & Sound", "\uE7F3", "Purple"),
        new("input", "Input", "\uE7FC", "Green"),
        new("storage", "Storage", "\uEDA2", "Teal"),
        new("ports", "Ports & Misc", "\uECF0", "Blue"),
        new("all", "All Settings", "\uF2C7", "Purple")
    ];
    private static NavPage AppPage(string group) => group switch
    {
        "global_input" => new(group, "Input Defaults", "\uE92E", "Green"),
        "global_display" => new(group, "Display Defaults", "\uE7F4", "Blue"),
        "global_sound" => new(group, "Sound Defaults", "\uE767", "Purple"),
        "global_whdload" => new(group, "WHDLoad", "\uE7B8", "Orange"),
        "global_touch" => new(group, "On-Screen Controls", "\uEDA4", "Teal"),
        "global_visual" => new(group, "Appearance", "\uE790", "Purple"),
        "global_paths" => new(group, "Folders & Logging", "\uE8D5", "Orange"),
        "global_updates" => new(group, "Updates", "\uF0C5", "Green"),
        "global_advanced" => new(group, "Advanced", "\uE9E9", "Blue"),
        _ => new(group, SettingsGroupTitle(group), "\uE713", "Blue")
    };

    private static FontIcon PageIcon(NavPage entry) => new()
    {
        Glyph = entry.Glyph, FontSize = 18,
        Style = (Style)Application.Current.Resources["Nav" + entry.Color]
    };

    private void RefreshCategories()
    {
        var machines = library.Items("machines");
        var counts = machines.CountBy(item => item.S("category")).OrderBy(pair => pair.Key, StringComparer.CurrentCultureIgnoreCase)
            .Select(pair => (Name: pair.Key, Count: pair.Value)).ToArray();
        int total = counts.Sum(item => item.Count);
        if (counts.Length == 1 && counts[0].Name.Length == 0) counts = [];
        if (Category is { } category && !counts.Any(item => item.Name == category)) currentPage = "machines";
        if (total == machineCount && counts.SequenceEqual(categories)) return;
        machineCount = total;
        categories = counts;
        SetNavigation();
    }

    private void SetNavigation()
    {
        navigating = true;
        navigation.MenuItems.Clear();
        navigation.FooterMenuItems.Clear();
        void Header(string title) => navigation.MenuItems.Add(new NavigationViewItemHeader { Content = title });
        void Add(NavPage entry, int? count = null, bool footer = false)
        {
            var item = new NavigationViewItem { Content = entry.Title, Tag = entry.Id, Icon = PageIcon(entry) };
            if (count is int value) item.InfoBadge = new InfoBadge { Value = value };
            AutomationProperties.SetAutomationId(item, "Page_" + entry.Id);
            AutomationProperties.SetName(item, entry.Title);
            if (footer) navigation.FooterMenuItems.Add(item); else navigation.MenuItems.Add(item);
        }
        if (session || InAppSettings)
        {
            Header(session ? "Machine Settings" : "App Settings");
            if (session) foreach (var entry in EditorPages) Add(entry);
            else foreach (var entry in appPages.Values) Add(entry);
            Add(new("machines", "Library", "\uE8F1", "Blue"), footer: true);
        }
        else
        {
            Header("Machines");
            Add(new("machines", "All Machines", "\uF0E2", "Blue"), machineCount > 0 ? machineCount : null);
            foreach (var (name, count) in categories)
                Add(new(CategoryPrefix + name, CategoryName(name), "\uE8D5", "Orange"), count);
            Header("Media");
            foreach (var entry in MediaPages) Add(entry);
            Header("System");
            Add(RomsPage);
            Add(new("app", "App Settings", "\uE713", "Blue"), footer: true);
        }
        SelectNavigation(currentPage);
        UpdateFooter();
    }

    private void SelectNavigation(string id)
    {
        navigating = true;
        bool results = query.Length > 0 && (session || InAppSettings);
        navigation.SelectedItem = results ? null : navigation.MenuItems.Concat(navigation.FooterMenuItems)
            .OfType<NavigationViewItem>().FirstOrDefault(item => (string)item.Tag == id);
        appTitleBar.IsBackButtonEnabled = session || id != "machines";
        navigating = false;
    }

    private async Task NavigateAsync(string id)
    {
        searchTimer.Stop();
        if (id == "app") id = appGroup;
        if (id == currentPage && query.Length == 0) { SelectNavigation(id); return; }
        if (!await FlushDraftsAsync()) { SelectNavigation(currentPage); return; }
        bool wasEditing = session, wasInSettings = InAppSettings;
        if (session && !EditorPages.Any(item => item.Id == id) && !await LeaveSessionAsync())
        {
            SelectNavigation(currentPage);
            return;
        }
        currentPage = id;
        ClearSearch();
        if (InAppSettings) appGroup = id;
        if (session != wasEditing || InAppSettings != wasInSettings) SetNavigation();
        await RenderCurrentPageAsync();
    }
}
