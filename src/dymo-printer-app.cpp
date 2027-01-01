// dymo-printer-app: an IPP printer application for DYMO Rhino and XTL label
// printers, built on PAPPL.
//
// Everything about the printers themselves is in dymo.hpp. This file only
// describes them to PAPPL and carries pixels and bytes between the two.
//
// A page from IPP is a page in dymo.hpp's sense: its width runs across the
// tape, its length along it, and the top row is printed first. Nothing is
// turned here.
//
// NONE OF THIS HAS BEEN TRIED ON A PRINTER YET. See docs/IPP.md.
#include "dymo.hpp"
#include "usblp.hpp"

#include <pappl/pappl.h>

#include <cstdlib>
#include <cstring>
#include <iostream>
#include <map>
#include <mutex>

using namespace dymo;
using std::cerr;
using std::endl;

////////////////////////////////////////////////////////////////////////////////
//
// Tapes as IPP media
//
// A tape is roll media as wide as the tape and as long as the label. Sizes
// are named for the tape width and a few handy lengths; any other length is
// covered by the roll_min/roll_max pair. Heat-shrink tube is told apart from
// tape by the media type, since the two can be the same width.
//

static const char* const tape_type = "labels";
static const char* const tube_type = "heat-shrink-tube";
static const char* const roll_source = "main-roll";
static const char* const driver_prefix = "dymo_";

constexpr int preset_lengths_mm[] = {50, 100, 200};
constexpr int default_length_mm = 100;
constexpr int shortest_mm = 10;
constexpr int longest_mm = 1000;

// Hundredths of a millimetre that are at least `dots` dots, and turn back
// into exactly `dots` when PAPPL divides them out again.
static int hmm(int dots, int dpi) {
	return (dots * 2540 + dpi - 1) / dpi;
}

static int width_hmm(const Model& model, const Tape& tape) {
	return hmm(tape.page_dots, model.dpi);
}

// The strip down each edge of the tape that cannot be printed on. dymo.hpp
// centres a page on the printable part, so the two sides are equal.
static int margin_hmm(const Model& model, const Tape& tape) {
	return hmm((tape.page_dots - tape.count + 1) / 2, model.dpi);
}

static string size_name(const Model& model, const Tape& tape, int length_mm) {
	char name[128];
	const string middle = "tape-" + std::to_string(tape.mm) + "mm-" + std::to_string(length_mm) + "mm";
	pwgFormatSizeName(name, sizeof(name), "om", middle.c_str(), width_hmm(model, tape), length_mm * 100, "mm");
	return name;
}

// What PAPPL is told about one model's media. PAPPL keeps pointers to the
// names, so they live here for as long as the program runs.
struct Media {
	vector<string> names;
	vector<string> types;
	string strings;   // English names of the sizes, as a .strings file
};

static Media make_media(const Model& model) {
	Media media;
	const Tape* narrowest = &model.tapes.front();
	const Tape* widest = narrowest;
	bool tube = false;

	for(const auto& tape : model.tapes) {
		if(tape.heat_shrink) {
			// Same width as a tape that is already listed.
			tube = tube || model.family == Family::Xtl;
			continue;
		}
		if(tape.page_dots < narrowest->page_dots)
			narrowest = &tape;
		if(tape.page_dots > widest->page_dots)
			widest = &tape;

		for(int length : preset_lengths_mm) {
			// A label much shorter than it is wide only confuses the
			// programs that print on it.
			if(length * 5 < tape.mm * 6)
				continue;
			media.names.push_back(size_name(model, tape, length));
			media.strings += "\"media." + media.names.back() + "\" = \"" + std::to_string(tape.mm) + " mm wide, " + std::to_string(length) + " mm long\";\n";
		}
	}

	char name[128];
	pwgFormatSizeName(name, sizeof(name), "roll", "max", width_hmm(model, *widest), longest_mm * 100, "mm");
	media.names.push_back(name);
	pwgFormatSizeName(name, sizeof(name), "roll", "min", width_hmm(model, *narrowest), shortest_mm * 100, "mm");
	media.names.push_back(name);

	media.types.push_back(tape_type);
	if(tube)
		media.types.push_back(tube_type);
	return media;
}

static const Media& media_of(const Model& model) {
	static const std::map<string, Media> all = [] {
		std::map<string, Media> made;
		for(const auto& m : models())
			made[m.name] = make_media(m);
		return made;
	}();
	return all.at(model.name);
}

static const Model* model_of_driver(const char* driver_name) {
	const string name = driver_name ? driver_name : "";
	if(name.compare(0, strlen(driver_prefix), driver_prefix) != 0)
		return nullptr;
	return find_model(name.substr(strlen(driver_prefix)));
}

// The tape a loaded medium stands for: the one nearest in width, if that is
// within a millimetre.
static const Tape* tape_of(const Model& model, const pappl_media_col_t& loaded) {
	const Tape* nearest = nullptr;
	int distance = 100;
	for(const auto& tape : model.tapes) {
		const int d = std::abs(width_hmm(model, tape) - loaded.size_width);
		if(!tape.heat_shrink && d < distance) {
			nearest = &tape;
			distance = d;
		}
	}
	if(!nearest)
		return nullptr;

	const bool tube = string(loaded.type) == tube_type;
	const Tape* exact = find_tape(model, nearest->mm, tube);
	return exact ? exact : nearest;
}

static pappl_media_col_t medium(const Model& model, const Tape& tape, int length_hmm) {
	pappl_media_col_t m = {};
	// Our own name for the size if it is one of the presets, else whatever
	// libcups calls it. (libcups hands back the same scratch structure
	// every time, so the name is copied out at once.)
	string name;
	for(const auto& preset : media_of(model).names) {
		pwg_media_t* size = pwgMediaForPWG(preset.c_str());
		if(size && size->width == width_hmm(model, tape) && size->length == length_hmm && preset.compare(0, 5, "roll_") != 0)
			name = preset;
	}
	if(name.empty())
		if(pwg_media_t* size = pwgMediaForSize(width_hmm(model, tape), length_hmm))
			name = size->pwg ? size->pwg : "";

	papplCopyString(m.size_name, name.c_str(), sizeof(m.size_name));
	m.size_width = width_hmm(model, tape);
	m.size_length = length_hmm;
	m.left_margin = m.right_margin = margin_hmm(model, tape);
	m.top_margin = m.bottom_margin = 0;
	papplCopyString(m.source, roll_source, sizeof(m.source));
	papplCopyString(m.type, tape.heat_shrink && media_of(model).types.size() > 1 ? tube_type : tape_type, sizeof(m.type));
	m.tracking = PAPPL_MEDIA_TRACKING_CONTINUOUS;
	return m;
}

static bool same_medium(const pappl_media_col_t& a, const pappl_media_col_t& b) {
	return string(a.size_name) == b.size_name && a.size_width == b.size_width && a.size_length == b.size_length && a.left_margin == b.left_margin &&
	       a.right_margin == b.right_margin && a.top_margin == b.top_margin && a.bottom_margin == b.bottom_margin && string(a.source) == b.source &&
	       string(a.type) == b.type && a.tracking == b.tracking;
}

////////////////////////////////////////////////////////////////////////////////
//
// Settings PAPPL keeps as attributes of the printer
//

static const char* const kept_attributes[] = {"offset-default",     "offset-supported",       "ignore-status-default",
                                              "ignore-status-supported", "finishings-default", "finishings-col-default"};

static bool can_cut(const Model& model) {
	return model.cut_command || model.cut_mode;
}

// "offset" moves the picture across the tape, for a printer whose tape does
// not sit quite where DYMO's numbers say. "ignore-status" sends jobs whatever
// the printer says about itself, in case this driver has the meaning of a
// status bit wrong. Cutting is on unless turned off.
static void add_settings(ipp_t* attrs, const Model& model) {
	ippAddInteger(attrs, IPP_TAG_PRINTER, IPP_TAG_INTEGER, "offset-default", 0);
	ippAddRange(attrs, IPP_TAG_PRINTER, "offset-supported", -model.head_dots / 2, model.head_dots / 2);
	ippAddBoolean(attrs, IPP_TAG_PRINTER, "ignore-status-default", false);
	ippAddBoolean(attrs, IPP_TAG_PRINTER, "ignore-status-supported", true);

	if(can_cut(model)) {
		ipp_t* trim = ippNew();
		ippAddString(trim, IPP_TAG_ZERO, IPP_TAG_KEYWORD, "finishing-template", nullptr, "trim");
		ippAddCollection(attrs, IPP_TAG_PRINTER, "finishings-col-default", trim);
		ippDelete(trim);
		ippAddInteger(attrs, IPP_TAG_PRINTER, IPP_TAG_ENUM, "finishings-default", IPP_FINISHINGS_TRIM);
	}
}

// Setting a printer's driver data throws away the attributes that came with
// the old data, so the ones above have to be carried across by hand.
static ipp_t* settings_of(pappl_printer_t* printer) {
	ipp_t* now = papplPrinterGetDriverAttributes(printer);
	ipp_t* kept = ippNew();
	for(const char* name : kept_attributes)
		if(ipp_attribute_t* attr = ippFindAttribute(now, name, IPP_TAG_ZERO))
			ippCopyAttribute(kept, attr, 0);
	ippDelete(now);
	return kept;
}

// A setting as text: the job's own value if it gave one, else the printer's
// default. PAPPL passes a vendor option on only if the job itself carried it.
static string setting(pappl_printer_t* printer, const pappl_pr_options_t& options, const string& name) {
	if(const char* value = cupsGetOption(name.c_str(), options.num_vendor, options.vendor))
		return value;

	char text[256] = "";
	ipp_t* attrs = papplPrinterGetDriverAttributes(printer);
	if(ipp_attribute_t* attr = ippFindAttribute(attrs, (name + "-default").c_str(), IPP_TAG_ZERO))
		ippAttributeString(attr, text, sizeof(text));
	ippDelete(attrs);
	return text;
}

// The range is the one the printer advertises. A job that asks for more gets
// the nearest it can have.
static int offset_of(pappl_printer_t* printer, const pappl_pr_options_t& options, const Model& model) {
	const int most = model.head_dots / 2;
	return std::clamp(atoi(setting(printer, options, "offset").c_str()), -most, most);
}

static bool ignore_status_of(pappl_printer_t* printer, const pappl_pr_options_t& options) {
	return setting(printer, options, "ignore-status") == "true";
}

////////////////////////////////////////////////////////////////////////////////
//
// The driver data for one printer
//

static bool start_job(pappl_job_t*, pappl_pr_options_t*, pappl_device_t*);
static bool start_page(pappl_job_t*, pappl_pr_options_t*, pappl_device_t*, unsigned);
static bool write_line(pappl_job_t*, pappl_pr_options_t*, pappl_device_t*, unsigned, const unsigned char*);
static bool end_page(pappl_job_t*, pappl_pr_options_t*, pappl_device_t*, unsigned);
static bool end_job(pappl_job_t*, pappl_pr_options_t*, pappl_device_t*);
static bool status(pappl_printer_t*);
static void identify(pappl_printer_t*, pappl_identify_actions_t, const char*);

static bool describe_printer(pappl_system_t*, const char* driver_name, const char*, const char*, pappl_pr_driver_data_t* data, ipp_t** attrs, void*) {
	const Model* model = model_of_driver(driver_name);
	if(!model)
		return false;
	const Media& media = media_of(*model);
	const Tape& tape = *find_tape(*model, "12");

	data->rstartjob_cb = start_job;
	data->rstartpage_cb = start_page;
	data->rwriteline_cb = write_line;
	data->rendpage_cb = end_page;
	data->rendjob_cb = end_job;
	data->status_cb = status;
	data->identify_cb = identify;

	papplCopyString(data->make_and_model, model->description, sizeof(data->make_and_model));
	data->ppm = 10;
	data->kind = static_cast<pappl_kind_t>(PAPPL_KIND_LABEL | PAPPL_KIND_ROLL);

	// Only 8-bit grey is offered, and nothing is forced, so PAPPL hands the
	// client's lines over untouched and the dithering is done here.
	data->color_supported = static_cast<pappl_color_mode_t>(PAPPL_COLOR_MODE_AUTO | PAPPL_COLOR_MODE_MONOCHROME | PAPPL_COLOR_MODE_BI_LEVEL);
	data->color_default = PAPPL_COLOR_MODE_MONOCHROME;
	data->raster_types = static_cast<pappl_raster_type_t>(PAPPL_PWG_RASTER_TYPE_BLACK_8 | PAPPL_PWG_RASTER_TYPE_SGRAY_8);
	data->force_raster_type = PAPPL_PWG_RASTER_TYPE_NONE;

	data->num_resolution = 1;
	data->x_resolution[0] = data->y_resolution[0] = data->x_default = data->y_default = model->dpi;

	data->sides_supported = data->sides_default = PAPPL_SIDES_ONE_SIDED;
	data->quality_default = IPP_QUALITY_NORMAL;
	data->orient_default = IPP_ORIENT_NONE;
	data->scaling_default = PAPPL_SCALING_AUTO;
	data->content_default = PAPPL_CONTENT_AUTO;
	data->identify_supported = data->identify_default = PAPPL_IDENTIFY_ACTIONS_DISPLAY;

	data->num_media = static_cast<int>(media.names.size());
	for(int i = 0; i < data->num_media; i++)
		data->media[i] = media.names[i].c_str();
	data->num_type = static_cast<int>(media.types.size());
	for(int i = 0; i < data->num_type; i++)
		data->type[i] = media.types[i].c_str();
	data->num_source = 1;
	data->source[0] = roll_source;
	data->tracking_supported = PAPPL_MEDIA_TRACKING_CONTINUOUS;

	// The margins are those of the tape that is loaded. They are put right
	// in follow_loaded_tape whenever the tape changes.
	data->borderless = false;
	data->bottom_top = 0;
	data->left_right = margin_hmm(*model, tape);
	data->media_ready[0] = data->media_default = medium(*model, tape, default_length_mm * 100);

	// PAPPL lets the default for finishings be changed only if it is also
	// named as a vendor option.
	data->vendor[data->num_vendor++] = "offset";
	data->vendor[data->num_vendor++] = "ignore-status";
	if(can_cut(*model)) {
		data->finishings = PAPPL_FINISHINGS_TRIM;
		data->vendor[data->num_vendor++] = "finishings";
	}

	if(!*attrs)
		*attrs = ippNew();
	add_settings(*attrs, *model);
	return true;
}

// Make the margins and the default medium agree with the loaded one, which
// the user may just have changed, or which `seen` (a tape an XTL reported)
// replaces.
static void follow_loaded_tape(pappl_printer_t* printer, const Model& model, const Tape* seen) {
	pappl_pr_driver_data_t data;
	papplPrinterGetDriverData(printer, &data);

	const Tape* tape = tape_of(model, data.media_ready[0]);
	if(!tape)
		tape = find_tape(model, "12");
	int length = data.media_ready[0].size_length;
	if(length < shortest_mm * 100 || length > longest_mm * 100)
		length = default_length_mm * 100;
	if(seen && seen != tape) {
		papplLogPrinter(printer, PAPPL_LOGLEVEL_INFO, "The printer has %s mm %s loaded.", std::to_string(seen->mm).c_str(), seen->heat_shrink ? "heat-shrink tube" : "tape");
		tape = seen;
	}

	const pappl_media_col_t loaded = medium(model, *tape, length);
	// A default of another length is left alone as long as it fits the tape.
	pappl_media_col_t usual = data.media_default;
	if(tape_of(model, usual) == tape && usual.size_length >= shortest_mm * 100 && usual.size_length <= longest_mm * 100)
		usual = medium(model, *tape, usual.size_length);
	else
		usual = loaded;

	if(data.left_right == loaded.left_margin && same_medium(loaded, data.media_ready[0]) && same_medium(usual, data.media_default))
		return;

	data.left_right = loaded.left_margin;
	data.media_ready[0] = loaded;
	data.media_default = usual;
	ipp_t* kept = settings_of(printer);
	if(!papplPrinterSetDriverData(printer, &data, kept))
		papplLogPrinter(printer, PAPPL_LOGLEVEL_ERROR, "Could not set the media for %s mm tape.", std::to_string(tape->mm).c_str());
	ippDelete(kept);
}

////////////////////////////////////////////////////////////////////////////////
//
// Bytes to and from the printer
//

// A file (when testing) cannot be read from. It gets a one-way port, and
// dymo.hpp then asks the printer nothing.
static bool two_way(pappl_printer_t* printer) {
	const char* uri = papplPrinterGetDeviceURI(printer);
	return uri && strncmp(uri, "file:", 5) != 0;
}

// PAPPL saves writes up, but the printers want each command or frame to
// arrive as it was written, so every write is flushed.
//
// A USB read must offer room for a whole packet or the packet is lost, so
// reads are always into a big buffer and what is not wanted yet is kept for
// next time.
//
// dymo.hpp reads with a 30 ms limit before every request, to clear out stale
// replies, and expects nothing back most of the time. PAPPL as released
// waits ten seconds in a USB read for a printer that says nothing and then
// calls it an error, which would make every request take ten seconds. The
// Makefile changes the copy of PAPPL this is linked with so that such a read
// gives up after 50 ms and returns 0. Other kinds of device may still hold
// a read for longer than asked.
static Port port_on(pappl_device_t* device, bool reads) {
	Port port;
	port.write = [device](const Bytes& bytes) {
		if(bytes.empty())
			return;
		if(papplDeviceWrite(device, bytes.data(), bytes.size()) < 0)
			throw std::runtime_error("could not write to the printer");
		papplDeviceFlush(device);
	};

	if(reads) {
		const auto kept = std::make_shared<Bytes>();
		port.read = [device, kept](size_t want, int timeout_ms) {
			const auto give_up = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
			while(kept->empty()) {
				unsigned char packet[512];
				const ssize_t n = papplDeviceRead(device, packet, sizeof(packet));
				if(n > 0)
					kept->assign(packet, packet + n);
				else if(n < 0 || std::chrono::steady_clock::now() >= give_up)
					return Bytes{};
				else
					pause_ms(5);   // for a device whose read does not wait at all
			}
			const size_t n = std::min(want, kept->size());
			const Bytes got(kept->begin(), kept->begin() + n);
			kept->erase(kept->begin(), kept->begin() + n);
			return got;
		};
	}
	return port;
}

////////////////////////////////////////////////////////////////////////////////
//
// A job: collect every page, then hand the lot to dymo.hpp
//

struct Job {
	const Model* model = nullptr;
	vector<Dots> pages;
	picture::Grey page;
	bool black_is_255 = false;
};

// More than this and something has gone wrong upstream.
constexpr unsigned widest_page = 4096;
constexpr unsigned longest_page = 40000;

static bool start_job(pappl_job_t* job, pappl_pr_options_t*, pappl_device_t*) {
	const Model* model = model_of_driver(papplPrinterGetDriverName(papplJobGetPrinter(job)));
	if(!model) {
		papplLogJob(job, PAPPL_LOGLEVEL_ERROR, "This printer has no DYMO driver.");
		return false;
	}
	Job* state = new Job;
	state->model = model;
	papplJobSetData(job, state);
	return true;
}

static bool start_page(pappl_job_t* job, pappl_pr_options_t* options, pappl_device_t*, unsigned) {
	Job* state = static_cast<Job*>(papplJobGetData(job));
	const auto& header = options->header;

	if(header.cupsBitsPerPixel != 8 || header.cupsBitsPerColor != 8) {
		papplLogJob(job, PAPPL_LOGLEVEL_ERROR, "Pages must be 8-bit grey, not %u bits per pixel.", header.cupsBitsPerPixel);
		return false;
	}
	if(header.cupsWidth == 0 || header.cupsHeight == 0 || header.cupsWidth > widest_page || header.cupsHeight > longest_page) {
		papplLogJob(job, PAPPL_LOGLEVEL_ERROR, "Unreasonable page of %u by %u dots.", header.cupsWidth, header.cupsHeight);
		return false;
	}

	// sgray_8 has white at 255, black_8 has it at 0.
	state->black_is_255 = header.cupsColorSpace == CUPS_CSPACE_K;
	state->page = picture::Grey(header.cupsWidth, header.cupsHeight);
	return true;
}

static bool write_line(pappl_job_t* job, pappl_pr_options_t*, pappl_device_t*, unsigned y, const unsigned char* line) {
	Job* state = static_cast<Job*>(papplJobGetData(job));
	picture::Grey& page = state->page;
	if(static_cast<int>(y) >= page.height)
		return true;

	if(state->black_is_255)
		std::transform(line, line + page.width, page.row(y), [](unsigned char p) { return static_cast<unsigned char>(255 - p); });
	else
		std::copy(line, line + page.width, page.row(y));
	return true;
}

static bool end_page(pappl_job_t* job, pappl_pr_options_t* options, pappl_device_t*, unsigned) {
	Job* state = static_cast<Job*>(papplJobGetData(job));
	// Solid black and white come through error diffusion unchanged, so it
	// is safe for text too. Bi-level is there for anti-aliased text that
	// should not be speckled.
	if(options->print_color_mode == PAPPL_COLOR_MODE_BI_LEVEL)
		state->pages.push_back(picture::threshold(state->page));
	else
		state->pages.push_back(picture::diffuse(state->page));
	state->page = picture::Grey();
	return true;
}

// What an XTL says is in it. Null if it does not say or this driver has no
// such tape; throws if it holds something that cannot be printed on, unless
// told to carry on regardless.
static const Tape* ask_loaded_tape(const Port& port, const Model& model, bool regardless = false) {
	const int part = ask_xtl_cartridge(port);
	const auto cartridge = xtl_cartridge(part);
	if(!cartridge)
		return nullptr;
	if(!cartridge->continuous) {
		if(regardless)
			return nullptr;
		throw std::runtime_error("cartridge " + std::to_string(part) + " holds pre-sized labels, which this driver cannot print yet");
	}
	return find_tape(model, cartridge->mm, cartridge->heat_shrink);
}

static void send_job(pappl_job_t* job, const pappl_pr_options_t& options, pappl_device_t* device, const Job& state) {
	pappl_printer_t* printer = papplJobGetPrinter(job);
	const Model& model = *state.model;
	const Log log = [job](const string& text) { papplLogJob(job, PAPPL_LOGLEVEL_INFO, "%s", text.c_str()); };
	const Port port = port_on(device, two_way(printer));

	// The tape is the one that is loaded, whatever size the job asked for.
	pappl_pr_driver_data_t data;
	papplPrinterGetDriverData(printer, &data);
	const Tape* tape = tape_of(model, data.media_ready[0]);
	Options how;
	how.ignore_status = ignore_status_of(printer, options);
	if(model.family == Family::Xtl && port.read)
		if(const Tape* seen = ask_loaded_tape(port, model, how.ignore_status)) {
			if(seen != tape)
				log(string("The printer has ") + seen->name + " tape loaded, not what it is set up for. Printing for " + seen->name + ".");
			tape = seen;
		}
	if(!tape)
		throw std::runtime_error("the loaded media is not a tape this printer takes");

	how.cut = (options.finishings & PAPPL_FINISHINGS_TRIM) != 0 || !can_cut(model);
	how.offset = offset_of(printer, options, model);
	how.job_id = static_cast<std::uint32_t>(papplJobGetID(job));

	log("Printing " + std::to_string(state.pages.size()) + (state.pages.size() == 1 ? " label on " : " labels on ") + tape->name + " tape" +
	    (!can_cut(model) ? "" : how.cut ? ", cutting" : ", not cutting") + ", offset " + std::to_string(how.offset) +
	    (how.ignore_status ? ", whatever the printer's status." : "."));
	print(port, model, *tape, state.pages, how, log);
}

static bool end_job(pappl_job_t* job, pappl_pr_options_t* options, pappl_device_t* device) {
	Job* state = static_cast<Job*>(papplJobGetData(job));
	papplJobSetData(job, nullptr);
	bool good = true;

	try {
		// Nothing has gone to the printer yet, so a cancelled job leaves
		// no half-printed label behind.
		if(papplJobIsCanceled(job))
			papplLogJob(job, PAPPL_LOGLEVEL_INFO, "Cancelled before anything was sent.");
		else if(state->pages.empty())
			papplLogJob(job, PAPPL_LOGLEVEL_INFO, "No pages to print.");
		else
			send_job(job, *options, device, *state);
	}
	catch(const std::exception& e) {
		papplLogJob(job, PAPPL_LOGLEVEL_ERROR, "%s", e.what());
		good = false;
	}
	delete state;
	return good;
}

////////////////////////////////////////////////////////////////////////////////
//
// Status
//
// PAPPL asks for this when a client asks about the printer, and only while
// no job is using the device, so a status request never lands in the middle
// of a job.
//

static pappl_preason_t reasons_for(const Status& status) {
	static const std::pair<unsigned, pappl_preason_t> table[] = {
		{no_cassette, PAPPL_PREASON_MEDIA_NEEDED}, {door_open, PAPPL_PREASON_COVER_OPEN}, {tape_jam, PAPPL_PREASON_MEDIA_JAM},
		{out_of_tape, PAPPL_PREASON_MEDIA_EMPTY}, {tape_low, PAPPL_PREASON_MEDIA_LOW}, {cutter_jam, PAPPL_PREASON_MEDIA_JAM},
		{no_power, PAPPL_PREASON_OTHER}, {head_hot, PAPPL_PREASON_OTHER}, {cassette_unreadable, PAPPL_PREASON_OTHER},
		{printer_error, PAPPL_PREASON_OTHER}, {something_odd, PAPPL_PREASON_OTHER},
	};
	unsigned reasons = PAPPL_PREASON_NONE;
	for(const auto& [problem, reason] : table)
		if(status.problems & problem)
			reasons |= reason;
	return static_cast<pappl_preason_t>(reasons);
}

// Opening the device and waiting for an answer takes a while, and clients
// ask often, so the printer is asked no more than this often. One that did
// not answer is left alone for longer: each try holds the client up for the
// two seconds an answer is waited for.
constexpr int ask_every_s = 5;
constexpr int ask_silent_every_s = 120;

static bool status(pappl_printer_t* printer) {
	static std::mutex one_at_a_time;
	static std::map<int, std::chrono::steady_clock::time_point> not_before;
	const std::lock_guard<std::mutex> lock(one_at_a_time);

	const Model* model = model_of_driver(papplPrinterGetDriverName(printer));
	if(!model)
		return false;
	follow_loaded_tape(printer, *model, nullptr);
	if(!two_way(printer))
		return true;

	const auto now = std::chrono::steady_clock::now();
	auto& next = not_before[papplPrinterGetID(printer)];
	if(now < next)
		return true;
	next = now + std::chrono::seconds(ask_every_s);

	// Null if a job has the device, or if the printer is not there.
	pappl_device_t* device = papplPrinterOpenDevice(printer);
	if(!device)
		return true;

	Status answer;
	const Tape* seen = nullptr;
	try {
		const Port port = port_on(device, true);
		// As before a job: finish any line a job that was cut short left
		// half sent, or the request would be taken for part of it.
		if(model->family == Family::Rhino)
			rhino_wake(port);
		answer = ask_status(port, *model);
		if(answer.answered && model->family == Family::Xtl && !(answer.problems & no_cassette))
			seen = ask_loaded_tape(port, *model);
	}
	catch(const std::exception& e) {
		papplLogPrinter(printer, PAPPL_LOGLEVEL_WARN, "Status: %s", e.what());
	}
	papplPrinterCloseDevice(printer);

	if(!answer.answered) {
		papplLogPrinter(printer, PAPPL_LOGLEVEL_DEBUG, "No answer to a status request.");
		next = std::chrono::steady_clock::now() + std::chrono::seconds(ask_silent_every_s);
		return true;
	}

	papplLogPrinter(printer, PAPPL_LOGLEVEL_DEBUG, "Status: %s", describe(answer).c_str());
	const pappl_preason_t reasons = reasons_for(answer);
	const unsigned ours = PAPPL_PREASON_MEDIA_NEEDED | PAPPL_PREASON_COVER_OPEN | PAPPL_PREASON_MEDIA_JAM | PAPPL_PREASON_MEDIA_EMPTY |
	                      PAPPL_PREASON_MEDIA_LOW | PAPPL_PREASON_OTHER;
	papplPrinterSetReasons(printer, reasons, static_cast<pappl_preason_t>(ours & ~reasons));
	if(seen)
		follow_loaded_tape(printer, *model, seen);
	return true;
}

// These printers have nothing to flash or beep on request.
static void identify(pappl_printer_t* printer, pappl_identify_actions_t, const char* message) {
	papplLogPrinter(printer, PAPPL_LOGLEVEL_INFO, "Identify: %s", message ? message : "this is the printer");
}

////////////////////////////////////////////////////////////////////////////////
//
// Finding printers
//

// Product ids of the DYMO USB devices plugged in, from sysfs.
static vector<int> dymo_products() {
	vector<int> products;
	const string base = "/sys/bus/usb/devices";
	DIR* dir = opendir(base.c_str());
	if(!dir)
		return products;
	while(const dirent* entry = readdir(dir)) {
		const string vendor = first_line(base + "/" + entry->d_name + "/idVendor");
		const string product = first_line(base + "/" + entry->d_name + "/idProduct");
		if(!vendor.empty() && !product.empty() && std::stoi(vendor, nullptr, 16) == usb_vendor)
			products.push_back(std::stoi(product, nullptr, 16));
	}
	closedir(dir);
	return products;
}

// The driver for a device PAPPL has found, or null if it is not ours. The
// device id normally names the model. If it is a DYMO that does not, fall
// back on the USB product id, provided only one DYMO device is plugged in.
static const char* driver_for_device(const char*, const char* device_uri, const char* device_id, void*) {
	static std::map<string, string> names;
	for(const auto& m : models())
		names[m.name] = driver_prefix + string(m.name);

	const string id = device_id ? device_id : "";
	const string uri = device_uri ? device_uri : "";
	if(id.find("DYMO") == string::npos && id.find("Dymo") == string::npos && uri.compare(0, 11, "usb://DYMO/") != 0)
		return nullptr;

	const Model* model = model_for(0, id);
	if(!model && id.find("Label") == string::npos) {
		const auto products = dymo_products();
		if(products.size() == 1)
			for(const auto& m : models())
				if(!model && m.usb_product == products[0])
					model = &m;
	}
	return model ? names[model->name].c_str() : nullptr;
}

////////////////////////////////////////////////////////////////////////////////
//
// The server
//

constexpr int default_port = 8000;

static pappl_loglevel_t log_level(const char* name) {
	static const std::pair<const char*, pappl_loglevel_t> levels[] = {
		{"fatal", PAPPL_LOGLEVEL_FATAL}, {"error", PAPPL_LOGLEVEL_ERROR}, {"warn", PAPPL_LOGLEVEL_WARN},
		{"info", PAPPL_LOGLEVEL_INFO}, {"debug", PAPPL_LOGLEVEL_DEBUG},
	};
	for(const auto& [text, level] : levels)
		if(name && string(name) == text)
			return level;
	return PAPPL_LOGLEVEL_INFO;
}

// Where jobs wait: next to PAPPL's state file.
static string spool_directory() {
	const char* config = getenv("XDG_CONFIG_HOME");
	const char* home = getenv("HOME");
	if(config && *config)
		return string(config) + "/dymo-printer-app.d";
	if(home && *home)
		return string(home) + "/.config/dymo-printer-app.d";
	return string(papplGetTempDir()) + "/dymo-printer-app" + std::to_string(getuid()) + ".d";
}

// The server answers on this machine only, and so has no use for TLS or
// passwords. Options: server-port, spool-directory, log-file, log-level,
// server-hostname, listen-hostname.
static pappl_system_t* make_system(int num_options, cups_option_t* options, void*) {
	const auto option = [&](const char* name) { return cupsGetOption(name, num_options, options); };

	int port = default_port;
	if(const char* value = option("server-port")) {
		char* end = nullptr;
		port = static_cast<int>(strtol(value, &end, 10));
		if(port <= 0 || port > 65535 || *end) {
			cerr << "dymo-printer-app: bad server-port " << value << endl;
			return nullptr;
		}
	}

	const string spool = option("spool-directory") ? option("spool-directory") : spool_directory();
	const auto flags = static_cast<pappl_soptions_t>(PAPPL_SOPTIONS_MULTI_QUEUE | PAPPL_SOPTIONS_WEB_INTERFACE | PAPPL_SOPTIONS_WEB_LOG | PAPPL_SOPTIONS_NO_TLS);
	pappl_system_t* system = papplSystemCreate(flags, "dymo-printer-app", port, "_print,_universal", spool.c_str(), option("log-file"),
	                                           log_level(option("log-level")), nullptr, false);
	if(!system)
		return nullptr;

	// With the host name "localhost" PAPPL announces the printers on the
	// loopback interface only. Left to itself PAPPL would also try to
	// rename the whole computer, hence the callback that does nothing.
	const char* host = option("server-hostname");
	const char* listen = option("listen-hostname");
	papplSystemSetHostNameCallback(system, [](pappl_system_t*, const char*, void*) {}, nullptr);
	papplSystemSetHostName(system, host ? host : "localhost");
	if(!option("private-server") && !papplSystemAddListeners(system, listen ? listen : "localhost")) {
		cerr << "dymo-printer-app: cannot listen on port " << port << ". Is it in use? Try -o server-port=N" << endl;
		papplSystemDelete(system);
		return nullptr;
	}

	static string strings;
	for(const auto& m : models())
		strings += media_of(m).strings;
	papplSystemAddStringsData(system, "/dymo-en.strings", "en", strings.c_str());
	papplSystemSetFooterHTML(system, "DYMO Rhino and XTL label printers. Not yet tested on a real printer.");
	return system;
}

int main(int argc, char** argv) {
	static vector<string> names;
	static vector<pappl_pr_driver_t> drivers;
	for(const auto& m : models())
		names.push_back(driver_prefix + string(m.name));
	for(size_t i = 0; i < models().size(); i++)
		drivers.push_back({names[i].c_str(), models()[i].description, nullptr, nullptr});

	return papplMainloop(argc, argv, "0.1.0", nullptr, static_cast<int>(drivers.size()), drivers.data(), driver_for_device, describe_printer, nullptr,
	                     nullptr, make_system, nullptr, nullptr);
}
