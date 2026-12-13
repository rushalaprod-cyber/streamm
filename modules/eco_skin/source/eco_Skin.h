#pragma once

// Ecosysteme skin, spec 1 (see spec/SKIN-SPEC.md in the ecosysteme repo).
//
// Usage in an AudioProcessorEditor:
//
//   eco::Skin skin { "myplugin", "My Plugin", "1.0.0" };
//
//   ctor:  skin.addColour ("accent", "Accent", juce::Colour (0xff3f8cff));
//          skin.addFont ("main", "Police");
//          skin.addTexture ("metal", "Métal brossé"); skin.addTexture ("none", "Aucune");
//          skin.registerControl (playButton, "transport.play", "Lecture", "Transport");
//          skin.onChange = [this] { refreshColours(); };
//          skin.attach (*this);
//          auto ws = skin.windowSize (900, 600); setSize (ws.getWidth(), ws.getHeight());
//
//   resized(): ...normal layout...; skin.applyLayout();   // always last
//
// The skin only changes look and layout, never audio processing.

namespace eco
{
enum ControlFlags
{
    canMove = 1,
    canHide = 2,
    canRename = 4,
    allFlags = canMove | canHide | canRename
};

class Skin : private juce::Timer
{
public:
    Skin (juce::String pluginId, juce::String displayName, juce::String version, juce::String kind = "plugin");
    ~Skin() override;

    //== declarations (before attach)
    void addColour (const juce::String& id, const juce::String& label, juce::Colour defaultColour,
                    const juce::String& group = "Couleurs");
    void addFont (const juce::String& id, const juce::String& label, const juce::String& defaultFamily = {});
    void addTexture (const juce::String& id, const juce::String& label);
    void setDefaultTexture (const juce::String& id);

    //== current values (defaults when the skin does not set them)
    juce::Colour colour (const juce::String& id) const;
    /** true when the skin sets this colour (false = the plugin keeps its own, e.g. its built-in theme) */
    bool hasColour (const juce::String& id) const { return colours.count (id) > 0; }
    bool hasFont (const juce::String& id = "main") const { auto it = fonts.find (id); return it != fonts.end() && it->second.isNotEmpty(); }
    juce::String fontFamily (const juce::String& id = "main") const;
    float fontScale() const noexcept { return scale; }
    juce::Font font (float height, bool bold = false, const juce::String& id = "main") const;
    juce::String texture() const;
    juce::Rectangle<int> windowSize (int defaultWidth, int defaultHeight) const;

    //== components
    void attach (juce::Component& editorRoot);
    /** label empty = the button / label text, else the component name. Only controls visible at
        the time (current page) are listed in the hub; their skin settings are kept for all pages. */
    void registerControl (juce::Component&, const juce::String& id, const juce::String& label = {},
                          const juce::String& group = {}, int flags = allFlags);
    /** Call at the very end of the root's resized(). */
    void applyLayout();

    /** Called on the message thread after colours / fonts / texture changed. Repaint from here. */
    std::function<void()> onChange;

    //== files
    static juce::File rootFolder();
    juce::File skinFile() const;
    juce::File manifestFile() const;
    juce::File previewFile() const;
    void reload();

private:
    struct ColourDecl { juce::String id, label, group; juce::Colour def; };
    struct FontDecl { juce::String id, label, def; };
    struct TexDecl { juce::String id, label; };
    struct Override { int dx = 0, dy = 0, dw = 0, dh = 0; bool hidden = false; bool hasLabel = false; juce::String label; };
    struct Control
    {
        juce::Component::SafePointer<juce::Component> comp;
        juce::String id, label, group;
        int flags = allFlags;
        juce::Rectangle<int> def;
        bool hiddenBySkin = false, visibleBeforeHide = true;
        bool haveOriginalText = false;
        juce::String originalText;
    };

    void timerCallback() override;
    void writeManifest();
    void writePreview();
    juce::var buildManifest() const;
    bool visibleInRoot (juce::Component&) const;
    static juce::String textOf (juce::Component&);
    static void setTextOf (juce::Component&, const juce::String&);
    static bool writeAtomically (const juce::File&, const juce::String&);

    juce::String pluginId, name, version, kind;
    std::vector<ColourDecl> colourDecls;
    std::vector<FontDecl> fontDecls;
    std::vector<TexDecl> texDecls;
    juce::String defaultTexture;

    std::map<juce::String, juce::Colour> colours;
    std::map<juce::String, juce::String> fonts;
    std::map<juce::String, Override> overrides;
    float scale = 1.0f;
    juce::String tex;
    int skinW = 0, skinH = 0, appliedW = 0, appliedH = 0;

    std::vector<Control> controls;
    juce::Component::SafePointer<juce::Component> root;
    juce::Time lastModified;
    bool hadFile = false, inLayout = false;
    juce::String lastManifestText;
    int ticks = 0, manifestCountdown = -1, previewCountdown = -1;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (Skin)
};
} // namespace eco
