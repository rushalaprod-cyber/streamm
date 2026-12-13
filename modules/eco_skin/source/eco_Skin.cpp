namespace eco
{
namespace
{
juce::Colour parseHex (juce::String s, juce::Colour fallback)
{
    s = s.trim().trimCharactersAtStart ("#");
    if (! s.containsOnly ("0123456789abcdefABCDEF")) return fallback;
    if (s.length() == 6) return juce::Colour ((juce::uint32) (0xff000000u | (juce::uint32) s.getHexValue32()));
    if (s.length() == 8) // #rrggbbaa
    {
        const auto v = (juce::uint32) s.getHexValue32();
        return juce::Colour ((juce::uint8) (v >> 24), (juce::uint8) (v >> 16), (juce::uint8) (v >> 8), (juce::uint8) v);
    }
    return fallback;
}

juce::String toHex (juce::Colour c)
{
    auto h = "#" + juce::String::toHexString ((int) (c.getARGB() & 0xffffffu)).paddedLeft ('0', 6);
    if (c.getAlpha() != 255) h << juce::String::toHexString ((int) c.getAlpha()).paddedLeft ('0', 2);
    return h;
}

int intProp (const juce::var& o, const char* k) { return (int) o.getProperty (k, 0); }
} // namespace

//==============================================================================
Skin::Skin (juce::String id, juce::String displayName, juce::String ver, juce::String k)
    : pluginId (std::move (id)), name (std::move (displayName)), version (std::move (ver)), kind (std::move (k))
{
}

Skin::~Skin() { stopTimer(); }

void Skin::addColour (const juce::String& id, const juce::String& label, juce::Colour def, const juce::String& group)
{
    colourDecls.push_back ({ id, label, group, def });
}
void Skin::addFont (const juce::String& id, const juce::String& label, const juce::String& def) { fontDecls.push_back ({ id, label, def }); }
void Skin::addTexture (const juce::String& id, const juce::String& label)
{
    texDecls.push_back ({ id, label });
    if (defaultTexture.isEmpty()) defaultTexture = id;
}
void Skin::setDefaultTexture (const juce::String& id) { defaultTexture = id; }

juce::Colour Skin::colour (const juce::String& id) const
{
    if (auto it = colours.find (id); it != colours.end()) return it->second;
    for (auto& d : colourDecls)
        if (d.id == id) return d.def;
    jassertfalse; // undeclared colour id
    return juce::Colours::magenta;
}

juce::String Skin::fontFamily (const juce::String& id) const
{
    if (auto it = fonts.find (id); it != fonts.end() && it->second.isNotEmpty()) return it->second;
    for (auto& d : fontDecls)
        if (d.id == id) return d.def;
    return {};
}

juce::Font Skin::font (float height, bool bold, const juce::String& id) const
{
    const auto fam = fontFamily (id);
    const int style = bold ? juce::Font::bold : juce::Font::plain;
    if (fam.isEmpty()) return juce::Font (juce::FontOptions (height * scale, style));
    return juce::Font (juce::FontOptions (fam, height * scale, style));
}

juce::String Skin::texture() const { return tex.isNotEmpty() ? tex : defaultTexture; }

juce::Rectangle<int> Skin::windowSize (int w, int h) const
{
    return { skinW > 0 ? skinW : w, skinH > 0 ? skinH : h };
}

//==============================================================================
juce::File Skin::rootFolder()
{
    auto base = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory);
   #if JUCE_MAC
    return base.getChildFile ("Application Support").getChildFile ("Ecosysteme");
   #else
    return base.getChildFile ("Ecosysteme");
   #endif
}
juce::File Skin::skinFile() const { return rootFolder().getChildFile ("skins").getChildFile (pluginId + ".json"); }
juce::File Skin::manifestFile() const { return rootFolder().getChildFile ("plugins").getChildFile (pluginId + ".json"); }
juce::File Skin::previewFile() const { return rootFolder().getChildFile ("plugins").getChildFile (pluginId + ".png"); }

bool Skin::writeAtomically (const juce::File& f, const juce::String& text)
{
    if (! f.getParentDirectory().createDirectory()) return false;
    auto tmp = f.getSiblingFile (f.getFileName() + ".tmp");
    return tmp.replaceWithText (text, false, false, "\n") && tmp.moveFileTo (f);
}

//==============================================================================
void Skin::attach (juce::Component& editorRoot)
{
    root = &editorRoot;
    reload();
    startTimer (100);
}

void Skin::registerControl (juce::Component& c, const juce::String& id, const juce::String& label,
                            const juce::String& group, int flags)
{
    for (auto& ctl : controls)
        if (ctl.id == id) { ctl.comp = &c; return; }
    Control ctl;
    ctl.comp = &c;
    ctl.id = id;
    ctl.label = label.isNotEmpty() ? label : (textOf (c).isNotEmpty() ? textOf (c) : (c.getName().isNotEmpty() ? c.getName() : id));
    ctl.group = group;
    ctl.flags = flags;
    controls.push_back (std::move (ctl));
}

void Skin::reload()
{
    const auto f = skinFile();
    colours.clear();
    fonts.clear();
    overrides.clear();
    scale = 1.0f;
    tex = {};
    skinW = skinH = 0;

    hadFile = f.existsAsFile();
    lastModified = hadFile ? f.getLastModificationTime() : juce::Time();

    if (hadFile)
    {
        const auto v = juce::JSON::parse (f.loadFileAsString());
        if (v.isObject() && (int) v.getProperty ("spec", 1) == 1)
        {
            if (auto* c = v["colors"].getDynamicObject())
                for (auto& p : c->getProperties())
                    for (auto& d : colourDecls)
                        if (d.id == p.name.toString())
                            colours[d.id] = parseHex (p.value.toString(), d.def);
            if (auto* fo = v["fonts"].getDynamicObject())
                for (auto& p : fo->getProperties())
                    fonts[p.name.toString()] = p.value.toString();
            scale = juce::jlimit (0.7f, 1.5f, (float) (double) v.getProperty ("fontScale", 1.0));
            tex = v["texture"].toString();
            if (auto w = v["window"]; w.isObject())
            {
                skinW = juce::jlimit (0, 4000, intProp (w, "w"));
                skinH = juce::jlimit (0, 3000, intProp (w, "h"));
            }
            if (auto* ctl = v["controls"].getDynamicObject())
                for (auto& p : ctl->getProperties())
                {
                    Override o;
                    o.dx = intProp (p.value, "dx");
                    o.dy = intProp (p.value, "dy");
                    o.dw = intProp (p.value, "dw");
                    o.dh = intProp (p.value, "dh");
                    o.hidden = (bool) p.value.getProperty ("hidden", false);
                    if (p.value.hasProperty ("label"))
                    {
                        o.hasLabel = true;
                        o.label = p.value["label"].toString();
                    }
                    overrides[p.name.toString()] = o;
                }
        }
    }

    if (onChange) onChange();

    if (root != nullptr)
    {
        if ((skinW > 0 && skinH > 0) && (skinW != appliedW || skinH != appliedH)
            && (skinW != root->getWidth() || skinH != root->getHeight()))
        {
            appliedW = skinW;
            appliedH = skinH;
            root->setSize (skinW, skinH); // triggers resized() -> applyLayout()
        }
        else
        {
            appliedW = skinW;
            appliedH = skinH;
            root->resized();
        }
        root->repaint();
        previewCountdown = 6;
    }
}

void Skin::applyLayout()
{
    if (root == nullptr || inLayout) return;
    const juce::ScopedValueSetter<bool> guard (inLayout, true);

    for (auto& ctl : controls)
    {
        auto* c = ctl.comp.getComponent();
        if (c == nullptr) continue;
        auto* parent = c->getParentComponent();
        if (parent == nullptr) continue;

        ctl.def = root->getLocalArea (parent, c->getBounds());

        const auto it = overrides.find (ctl.id);
        const Override o = it != overrides.end() ? it->second : Override {};

        if ((ctl.flags & canMove) && (o.dx || o.dy || o.dw || o.dh))
        {
            auto b = juce::Rectangle<int> (ctl.def.getX() + o.dx, ctl.def.getY() + o.dy,
                                           juce::jmax (4, ctl.def.getWidth() + o.dw), juce::jmax (4, ctl.def.getHeight() + o.dh));
            c->setBounds (parent->getLocalArea (root, b));
        }

        const bool hide = (ctl.flags & canHide) && o.hidden;
        if (hide && ! ctl.hiddenBySkin)
        {
            ctl.visibleBeforeHide = c->isVisible();
            ctl.hiddenBySkin = true;
        }
        if (hide)
            c->setVisible (false);
        else if (ctl.hiddenBySkin)
        {
            ctl.hiddenBySkin = false;
            c->setVisible (ctl.visibleBeforeHide);
        }

        if (ctl.flags & canRename)
        {
            if (o.hasLabel && o.label.isNotEmpty())
            {
                if (! ctl.haveOriginalText)
                {
                    ctl.originalText = textOf (*c);
                    ctl.haveOriginalText = true;
                }
                setTextOf (*c, o.label);
            }
            else if (ctl.haveOriginalText)
            {
                setTextOf (*c, ctl.originalText);
                ctl.haveOriginalText = false;
            }
        }
    }

    const auto text = juce::JSON::toString (buildManifest(), false);
    if (text != lastManifestText)
        manifestCountdown = 5;
    previewCountdown = juce::jmax (previewCountdown, 8);
}

bool Skin::visibleInRoot (juce::Component& c) const
{
    for (auto* p = &c; p != nullptr && p != root.getComponent(); p = p->getParentComponent())
        if (! p->isVisible()) return false;
    return true;
}

juce::String Skin::textOf (juce::Component& c)
{
    if (auto* b = dynamic_cast<juce::Button*> (&c)) return b->getButtonText();
    if (auto* l = dynamic_cast<juce::Label*> (&c)) return l->getText();
    return {};
}

void Skin::setTextOf (juce::Component& c, const juce::String& t)
{
    if (auto* b = dynamic_cast<juce::Button*> (&c)) { if (b->getButtonText() != t) b->setButtonText (t); }
    else if (auto* l = dynamic_cast<juce::Label*> (&c)) { if (l->getText() != t) l->setText (t, juce::dontSendNotification); }
}

//==============================================================================
juce::var Skin::buildManifest() const
{
    auto* m = new juce::DynamicObject();
    m->setProperty ("spec", 1);
    m->setProperty ("id", pluginId);
    m->setProperty ("name", name);
    m->setProperty ("version", version);
    m->setProperty ("kind", kind);

    auto* w = new juce::DynamicObject();
    w->setProperty ("w", root != nullptr ? root->getWidth() : 0);
    w->setProperty ("h", root != nullptr ? root->getHeight() : 0);
    bool resizable = false;
   #if JUCE_MODULE_AVAILABLE_juce_audio_processors
    if (auto* ed = dynamic_cast<juce::AudioProcessorEditor*> (root.getComponent())) resizable = ed->isResizable();
   #endif
    w->setProperty ("resizable", resizable);
    m->setProperty ("window", juce::var (w));

    juce::Array<juce::var> cols, fnts, texs, ctls;
    for (auto& d : colourDecls)
    {
        auto* o = new juce::DynamicObject();
        o->setProperty ("id", d.id); o->setProperty ("label", d.label); o->setProperty ("group", d.group); o->setProperty ("default", toHex (d.def));
        cols.add (juce::var (o));
    }
    for (auto& d : fontDecls)
    {
        auto* o = new juce::DynamicObject();
        o->setProperty ("id", d.id); o->setProperty ("label", d.label); o->setProperty ("default", d.def);
        fnts.add (juce::var (o));
    }
    for (auto& d : texDecls)
    {
        auto* o = new juce::DynamicObject();
        o->setProperty ("id", d.id); o->setProperty ("label", d.label);
        texs.add (juce::var (o));
    }
    for (auto& c : controls)
    {
        if (c.comp == nullptr) continue;
        if (! c.hiddenBySkin && ! visibleInRoot (*c.comp)) continue; // other page / closed panel
        auto* o = new juce::DynamicObject();
        o->setProperty ("id", c.id); o->setProperty ("label", c.label); o->setProperty ("group", c.group);
        o->setProperty ("x", c.def.getX()); o->setProperty ("y", c.def.getY());
        o->setProperty ("w", c.def.getWidth()); o->setProperty ("h", c.def.getHeight());
        o->setProperty ("move", (c.flags & canMove) != 0);
        o->setProperty ("hide", (c.flags & canHide) != 0);
        o->setProperty ("rename", (c.flags & canRename) != 0 && textOf (*c.comp).isNotEmpty());
        ctls.add (juce::var (o));
    }
    m->setProperty ("colors", cols);
    m->setProperty ("fonts", fnts);
    m->setProperty ("textures", texs);
    m->setProperty ("defaultTexture", defaultTexture);
    m->setProperty ("controls", ctls);
    return juce::var (m);
}

void Skin::writeManifest()
{
    auto v = buildManifest();
    lastManifestText = juce::JSON::toString (v, false);
    if (auto* o = v.getDynamicObject())
        o->setProperty ("updated", juce::Time::getCurrentTime().toISO8601 (true));
    writeAtomically (manifestFile(), juce::JSON::toString (v, false));
}

void Skin::writePreview()
{
    if (root == nullptr || root->getWidth() <= 0 || root->getHeight() <= 0) return;
    if (! root->isShowing()) { previewCountdown = 10; return; } // window not on screen yet: retry
    const auto img = root->createComponentSnapshot (root->getLocalBounds(), true, 1.0f);
    const auto f = previewFile();
    if (! f.getParentDirectory().createDirectory()) return;
    auto tmp = f.getSiblingFile (f.getFileName() + ".tmp");
    tmp.deleteFile();
    {
        juce::FileOutputStream out (tmp);
        if (! out.openedOk()) return;
        juce::PNGImageFormat png;
        if (! png.writeImageToStream (img, out)) return;
    }
    tmp.moveFileTo (f);
}

void Skin::timerCallback()
{
    if (++ticks % 5 == 0) // ~500 ms: has the hub written a new skin?
    {
        const auto f = skinFile();
        const bool exists = f.existsAsFile();
        if (exists != hadFile || (exists && f.getLastModificationTime() != lastModified))
            reload();
    }
    if (ticks % 10 == 0 && root != nullptr && manifestCountdown < 0
        && juce::JSON::toString (buildManifest(), false) != lastManifestText)
    {
        manifestCountdown = 2; // a page or panel changed: tell the hub, with a new capture
        previewCountdown = juce::jmax (previewCountdown, 4);
    }
    if (manifestCountdown >= 0 && manifestCountdown-- == 0) writeManifest();
    if (previewCountdown >= 0 && previewCountdown-- == 0) writePreview();
}
} // namespace eco
