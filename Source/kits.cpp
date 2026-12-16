/*
written at 2023-26 by Peter Semiletov
this code is the public domain
*/

#include <iostream>
#include <fstream>
#include <sstream>
#include <execution>
#include <algorithm>
#include <string>
#include <chrono>
#include <random>
#include <filesystem>
#include <cctype> // для std::isspace

#include <stdio.h>
#include <stdlib.h>
#include <math.h>


#include "kits.h"
#include "utl.h"
#include "resampler.h"

#include "synth.h"



std::mt19937 rnd_mt19937;
const uint64_t SEED = 123456789ULL;



int get_rnd (int ta, int tb)
{
  std::uniform_int_distribution <> distrib (ta, tb);
  return distrib (rnd_mt19937);
}


std::string get_part (std::string &s)
{
  size_t first = s.find ("[");
  size_t last = s.find ("]", first);

  if (first == std::string::npos)
     return std::string("");

  if (last == std::string::npos)
     return std::string("");

  std::string result = s.substr (first + 1, last - first - 1);
  s.erase (first, last - first + 1); //remove extracted part from the source

  return result;
}


void rnd_init()
{
  rnd_mt19937.seed (std::chrono::system_clock::now().time_since_epoch().count());
}


juce::AudioBuffer <float>* CDrumLayer::load_whole_sample (const std::string &fname, int offset)
{
  // std::cout << "@@@@@ CDrumLayer::load_whole_sample: " << fname << std::endl;

  if (! file_exists (fname))
      return 0;


  juce::File fl (fname);
  juce::InputStream *fs = new juce::FileInputStream (fl); //will be deleted by reader

  juce::AudioFormatReader *reader = 0;

  std::string ext = get_file_ext (fname);
  ext = string_to_lower (ext);

  if (ext == "wav")
      reader = WavAudioFormat().createReaderFor (fs, true);

  if (ext == "flac")
      reader = FlacAudioFormat().createReaderFor (fs, true);

  if (ext == "ogg")
      reader = OggVorbisAudioFormat().createReaderFor (fs, true);

  #ifndef __APPLE__
  #if defined(JUCE_USE_MP3AUDIOFORMAT) \
  || (defined(__has_include) && __has_include(<juce_audio_formats/juce_MP3AudioFormat.h>))
  if (ext == "mp3")
    reader = MP3AudioFormat().createReaderFor (fs, true);
  #else
  if (ext == "mp3")
  {
    // MP3 support not compiled in — skip and log
    std::cerr << "MP3 support not available in this build, skipping file: " << fname << "\n";
    // reader stays nullptr; function will return 0 below
  }
  #endif
  #endif

  if (ext == "aiff" || ext == "aif" )
      reader = AiffAudioFormat().createReaderFor (fs, true);

  if (! reader)
     {
      delete fs; //fixed
      return 0;
     }


  // std::cout << "getFormatName: " << reader->getFormatName()  << std::endl;
  //juce::AudioBuffer <float> *buffer = new juce::AudioBuffer<float>;

  int bufsize = (int) reader->lengthInSamples - offset; //offset is for SFZ


  if (bufsize <= 0) //оффсет в итоге неправильный, уводит размер буфера в минус
     {
      bufsize = (int) reader->lengthInSamples;
      offset = 0;   //в топку неправильный оффсет, иначе read ничего не прочитает
     }

  juce::AudioBuffer <float> *buffer = new juce::AudioBuffer<float> (1, bufsize);


  // if (! reader->read (buffer,  0, bufsize, 0,  true, true))
  //   if (! reader->read (buffer,  0, bufsize, offset,  true, true))
  if (! reader->read (buffer,  0, bufsize, offset,  true, false)) //read just left channel
     {
      std::cout << "! reader->read from: " << fname << "\n";

      delete reader;
      delete buffer;
      return 0;
     }

  samplerate = reader->sampleRate;
  //   length_in_samples = reader->lengthInSamples;

  length_in_samples = bufsize;

  delete reader;
  return buffer;
}




juce::AudioBuffer <float>* CDrumLayer::load_whole_sample_resampled (const std::string &fname, int sess_samplerate, int offset)
{

  juce::AudioBuffer <float>* buffer = load_whole_sample (fname, offset);

  if (! buffer)
  {
    std::cout << "load error: " << fname << "\n";
    return 0;
  }

  if (samplerate == sess_samplerate)
    return buffer;

  const float *input_buffer = buffer->getReadPointer(0); //ЗАМЕНИТЬ НА getReadPointer(0)?

  if (! input_buffer)
  {
    delete buffer;
    return 0;
  }

  //else we need to resample

  float ratio = (float) sess_samplerate / samplerate;

  // std::cout << "ratio: " << ratio << std::endl;

  //double dratio = (double) sess_samplerate / samplerate;

  size_t output_frames_count = ratio * length_in_samples;

  //size_t output_frames_count = static_cast<size_t>(std::ceil(ratio * length_in_samples));

  //make mono (1-channel) buffer out_buf
  juce::AudioBuffer<float> *out_buf = new juce::AudioBuffer <float> (1, output_frames_count);

  //out_buf->clear(); //НЕ БЫЛО И НЕ МЕШАЛО

  Resample *resampler = resampleInit (1,  //channels
                                      4,//int numTaps
                                      4,// int numFilters,
                                      0.5,//double lowpassRatio,
                                      SUBSAMPLE_INTERPOLATE | BLACKMAN_HARRIS | INCLUDE_LOWPASS);//int flags);

                                      ResampleResult result = resampleProcess (resampler,
                                                                               buffer->getArrayOfReadPointers(),
                                                                               length_in_samples,
                                                                               out_buf->getArrayOfWritePointers(),
                                                                               output_frames_count,
                                                                               (double)ratio);


                                      resampleFree (resampler);

                                      //std::shared_ptr <speex_resampler_cpp::Resampler> rs = speex_resampler_cpp::createResampler (length_in_samples, 1, samplerate, sess_samplerate);
                                      //rs->read (input_buffer);
                                      //int frames_written = rs->write (out_buf->getWritePointer(0), output_frames_count);

                                      samplerate = sess_samplerate;
                                      length_in_samples = output_frames_count;

                                      //  std::cout << "length_in_samples: " << length_in_samples << std::endl;

                                      delete buffer;

                                      return out_buf;
}


/*
void CDrumLayer::load (const std::string &fname, int offset)
{
//  std::cout << "void CDrumLayer::load (const std::string &fname): " <<
  //              fname << " : " << session_samplerate << std::endl;

  audio_buffer = load_whole_sample_resampled (fname, session_samplerate, offset);

  if (! audio_buffer)
     {
      std::cout << "CDrumLayer::load ERROR: " << fname << std::endl;
      return;
     }

  file_name = fname;

  if (audio_buffer->getNumSamples() > 0)
      channel_data = audio_buffer->getReadPointer (0);
}
*/


//loads the formula, sets internal info, data, file_name

void CDrumLayer::load_formula (const std::string &formula)
{

  //std::cout << "void CDrumLayer::load_formual " << formula << " : " << session_samplerate << "\n";
  //std::cout << "read_actually: " << read_actually << "\n";


  file_name = formula;

  if (! read_actually)
    return;


  std::vector <std::string> v = split_string_to_vector (formula, "^", false);

  if (v.size() != 2)
     return;

  //is_formula = true;

  file_name = v.at (0);

  //std::cout << "FILENAME:" << file_name << "\n";

  //std::cout << "FORMULA:" << v.at (1) << "\n";



  audio_buffer = render_synth_sample (v.at (1), session_samplerate, false);

  if (! audio_buffer)
     return;

  length_in_samples = audio_buffer->getNumSamples();

  if (audio_buffer->getNumSamples() > 0)
     channel_data = audio_buffer->getReadPointer (0);


 //std::cout << "22222\n";

}


void CDrumLayer::load (const std::string &fname, int offset)
{
  //std::cout << "void CDrumLayer::load (const std::string &fname): " <<
    //            fname << " : " << session_samplerate << std::endl;

  //audio_buffer = load_whole_sample_resampled (fname, session_samplerate, offset);


  std::string ext = get_file_ext (fname);
  file_name = fname;

  if (! read_actually)
    return;

  //FIXME проверить как это отображается в слотах ваще
 if (ext == "syn") //вообще на кой они нужны, син-файлы
    {
     audio_buffer = render_synth_sample (fname, session_samplerate);
     is_formula = true;
     file_name = fname;
    }

  else
      audio_buffer = load_whole_sample_resampled (fname, session_samplerate, offset);


  if (! audio_buffer)
     {
      std::cout << "CDrumLayer::load ERROR: " << fname << "\n";
      return;
     }


//FIXME: ВОТ ТУТ УТОЧНИТЬ

      length_in_samples = audio_buffer->getNumSamples();


     if (audio_buffer->getNumSamples() > 0)
        channel_data = audio_buffer->getReadPointer (0);

  //   length_in_samples = audio_buffer->getNumSamples();


}


CDrumLayer::CDrumLayer (CDrumSample *s)
{
  drum_sample = s;
  session_samplerate = drum_sample->session_samplerate;
  sample_offset = 0;
  audio_buffer = 0;
  length_in_samples = 0;
  channel_data = 0;
  read_actually = false;
  is_formula = false;
}


void CDrumLayer::print()
{
  std::cout << "sample layer -- start\n";
  std::cout << "file_name: " << file_name << "\n";
  std::cout << "min: " << min << "\n";
  std::cout << "max: " << max << "\n";
  std::cout << "sample layer -- end\n";
}


CDrumLayer::~CDrumLayer()
{
  if (audio_buffer)
     delete audio_buffer;
}


CDrumSample::CDrumSample (int sample_rate)
{
  session_samplerate = sample_rate;
  current_layer = 0;
  velocity = 0.0f;
  //hihat_open = false;
  //hihat_close = false;
  active = false;
  robin_counter = -1;
  layer_index_mode = LAYER_INDEX_MODE_VEL;
  mapped_note = 0;
  mute_group = -1;
  reverse_order_mode = false;
  check_for_synpak = false;
  show_instrument_name_for_alts = false;
}


CDrumSample::~CDrumSample()
{
  for (size_t i = 0; i < v_layers.size(); i++)
      {
       if (v_layers[i]) 
          delete v_layers[i];
      }
}


void CDrumSample::load_actually()
{
  #ifndef _WIN32
  // Получаем количество логических потоков системы
  unsigned int hw_threads = std::thread::hardware_concurrency();

  // Делим на 2, чтобы задействовать только физические ядра,
  // но защищаемся от слишком низких значений (минимум 2 потока)
  int num_t = std::max(2u, hw_threads / 2);

  // При желании можно поставить разумный потолок (например, не больше 8 или 16),
  // если плагин запустится на мощном 32-ядерном монстре
  //num_t = std::min(num_t, 8);

  #pragma omp parallel for num_threads(num_t)
  #endif
  for (size_t i = 0; i < v_layers.size(); i++)
      {
       CDrumLayer *l = v_layers[i];
       if (!l)
         continue;

       l->read_actually = true;

      if (l->is_formula)
         l->load_formula (l->file_name.c_str());
      else
          l->load (l->file_name.c_str());
     }
}


void CDrumSample::sample_next()
{
 // if (current_layer < v_layers.size() - 1)
   //   current_layer++;
  if (static_cast<size_t>(current_layer + 1) < v_layers.size())
     current_layer++;
}


void CDrumSample::sample_prev()
{
  if (current_layer > 0) 
     current_layer--;
}


std::string CDrumSample::get_name (bool by_current_layer)
{
  if (by_current_layer)
     {
      std::string result;
    // if (current_layer > v_layers.size() - 1)
      if (v_layers.empty() || current_layer >= v_layers.size())
          return result;


      result = v_layers[current_layer]->file_name;

      if (! check_for_synpak)
          result = get_last_part (result);


      std::string num = std::to_string (current_layer + 1);
      int zeroes = 3 - num.size();
      num.insert (0, zeroes, '0');

      if (show_instrument_name_for_alts)
         result = name + ":" + num + ":" + result;
      else
          result = num + ":" + result;

      return result; 
     }
  return name;
}


//used for Hydrogen-format kits 
size_t CDrumSample::map_velo_to_layer_number (float velo)
{
  if (v_layers.size() == 1)
     return 0; //return zero pos layer if we have just one layer

  size_t result = 0;

  //search for the layer within its min..max velo
  for (size_t i = 0; i < v_layers.size(); i++)
      {
       if (v_layers[i]->min <= velo &&
          (v_layers[i]->max > velo || //да, тут всё верно 
          (v_layers[i]->max == 1 && velo == 1)))
          {
           result = i;
           break;
          }
       }

  return result;
}


//used for Drumlabooh and SFZ kits
size_t CDrumSample::map_uint_velo_to_layer_number (int velo)
{
  if (v_layers.size() == 1)
     return 0; //return zero pos layer if we have just one layer

  size_t result = 0;

  //search for the layer within its umin..umax velo
  for (size_t i = 0; i < v_layers.size(); i++)
      {
       if (velo >= v_layers[i]->umin && 
           velo <= v_layers[i]->umax)
          {
           result = i;
           break;
          }
       }

  return result;
}


void CDrumSample::add_layer()
{
  CDrumLayer *l = new CDrumLayer (this);
  v_layers.push_back (l);
}


void CDrumSample::print()
{
  std::cout << "CDrumSample -- start\n";

  std::cout << "id: " << id << "\n";
  std::cout << "name: " << name << "\n";
//  cout << "midiOutNote: " << midiOutNote << endl;

  for (auto l: v_layers)
      {
       l->print();
      }

  std::cout << "CDrumSample -- end\n";
}


void CDrumSample::print_stats()
{
//  cout << "id: " << id << endl;
  std::cout << "name: " << name << "\n";
 // cout << "midiOutNote: " << midiOutNote << endl;
}


CHydrogenXMLWalker::CHydrogenXMLWalker (CDrumKit *hkit)
{
  kit = hkit;
  drumkit_info_passed = false;
  drumkitComponent_passed = false;
}


bool CHydrogenXMLWalker::for_each (pugi::xml_node &node)
{
  std::string node_name = node.name();
  pugi::xml_text txt = node.text();

   //if (node_name == "drumkit_info")
     // drumkit_info_passed = true;

  if (node_name == "drumkitComponent")
     drumkit_info_passed = true;

  if (node_name == "instrument")
     drumkitComponent_passed = true;

  if (node_name == "name" && ! drumkit_info_passed)
     kit->kit_name = txt.as_string();

  if (node_name == "name" && drumkit_info_passed && drumkitComponent_passed)
     if (kit->sample_counter != 0)
         kit->temp_sample->name = txt.as_string();

  if (node_name == "id" && drumkit_info_passed && drumkitComponent_passed)
     if (kit->sample_counter != 0)
         kit->temp_sample->id = txt.as_int();

  if (node_name == "min" && drumkit_info_passed && drumkitComponent_passed)
     if (kit->sample_counter != 0)
         kit->temp_sample->v_layers.back()->min = txt.as_float();

  if (node_name == "max" && drumkit_info_passed && drumkitComponent_passed)
     if (kit->sample_counter != 0)
         kit->temp_sample->v_layers.back()->max = txt.as_float();

  if (node_name == "image")
     kit->image_fname = kit->kit_dir + "/" + txt.as_string();


  if (node_name == "instrument")
     {
      drumkit_info_passed = true;

      if (kit->sample_counter >= MAX_SAMPLES) //WE DON'T LOAD MORE THAN 36 SAMPLES
         return false;

      //is current kit->temp_sample empty?
      //не срабатывает если пуст последний элемент  
       
      if (kit->temp_sample)
         { 
          if (kit->temp_sample->v_layers.size() == 0)
             {   
              kit->sample_counter--;
              if (kit->sample_counter >= 0) //NEW CHECK!
                 {
                  delete kit->a_samples[kit->sample_counter];
                  kit->temp_sample = 0;
                 } 
              }
          else    
          if (kit->temp_sample->v_layers.at(0)->file_name.empty())
             {   
              kit->sample_counter--;
              if (kit->sample_counter >= 0) //NEW CHECK!
                 {
                  delete kit->a_samples[kit->sample_counter];
                  kit->temp_sample = 0;
                 } 
              }
         }
      // 
       
      kit->temp_sample = kit->add_sample (kit->sample_counter++);

      if (! kit->layers_supported) //non-layered
         kit->temp_sample->add_layer(); //add default layer
     }


  if (node_name == "layer" && kit->temp_sample)
     {
      if (kit->sample_counter != 0)
          kit->temp_sample->add_layer();
     }

  if (node_name == "muteGroup" && kit->temp_sample)
     {
      kit->temp_sample->mute_group = txt.as_int();
      kit->mute_groups_auto = false;
     }

//NEW
  if (node_name == "midiOutNote" && kit->temp_sample)
     {
       //
      //kit->temp_sample->mapped_note = txt.as_int();
      kit->temp_sample->mapped_note = txt.as_int();
      kit->temp_sample->mapped_note = (kit->temp_sample->mapped_note >= 0 && kit->temp_sample->mapped_note < 128) ? kit->temp_sample->mapped_note : 0;

      kit->map_samples[kit->temp_sample->mapped_note] = kit->temp_sample;
      kit->has_mapping = true;
     }
 
     
  if (node_name == "filename" && kit->temp_sample)
     {
      std::string fname = txt.as_string();
      
      if (fname.empty())
          return false;
      
      std::string path = kit->kit_dir + "/" + fname;
      std::string sample_name = kit->temp_sample->name;

      if (kit->sample_counter != 0)
          if (kit->temp_sample->v_layers.size() != 0)
              kit->temp_sample->v_layers.back()->load (path.c_str());
     }


  return true;
}


std::string trim (const std::string& str) 
{
  size_t first = 0;
  size_t last = str.length();

    // Находим первый непробельный символ
  while (first < last && std::isspace(static_cast<unsigned char>(str[first]))) 
        {
         ++first;
        }

  // Находим последний непробельный символ
  while (last > first && std::isspace(static_cast<unsigned char>(str[last - 1]))) 
        {
         --last;
        }

  // Возвращаем подстроку без начальных и конечных пробелов
  return str.substr (first, last - first);
}

//NEW FOR MAC
static inline std::string parent_path_of (const std::string &fullpath)
{
    size_t pos = fullpath.find_last_of("/\\");
    if (pos == std::string::npos)
        return std::string("");
    return fullpath.substr(0, pos);
}


void CDrumKit::load_labooh_xml (const std::string &data)
{
  // std::cout << "void CDrumKit::load_labooh_xml (const std::string &data)\n";

  if (data.empty())
     return;

  size_t sep_pos = kit_dir.rfind (DIR_SEPARATOR);
  kit_name = kit_dir.substr (sep_pos + 1);

  kit_type = KIT_TYPE_DRUMLABOOH;

  pugi::xml_document doc;

  // cout << "loading kit: " << fname << endl;
  //cout << "source: " << source << endl;

  pugi::xml_parse_result result = doc.load_buffer (data.c_str(), data.size());

  if (! result)
      return;

  pugi::xml_node samples = doc.child ("root");

  //  std::string str_kit_type = samples.attribute ("type").value();
  //if (str_kit_type == "alt")
  // kit_type = KIT_TYPE_ALTDRUMLABOOH;


  for (pugi::xml_node item_sample = samples.first_child(); item_sample; item_sample = item_sample.next_sibling())
      {
    // std::cout << item_sample.text().as_string() << std::endl;

      if (sample_counter == MAX_SAMPLES) //WE DON'T LOAD MORE THAN 36 SAMPLES
         break;

    //load samples

      std::string fname = item_sample.text().as_string(); //file name[s]

      fname = trim (fname);

      if (fname.empty())
         continue;
    //////

    //std::cout << "item_sample " << item_sample.attribute("Filename").value() << "\n";
      temp_sample = add_sample (sample_counter++);

      auto cancel_sample_loading = [&]()
          {
           // Удаляем маппинг ноты, если он успел прописаться
           if (! item_sample.attribute("note").empty())
              {
               int note = std::stoi (item_sample.attribute ("note").value());
               // map_samples.erase (note);
               if (note >= 0 && note < 128)
                  map_samples[note] = nullptr;
              }
           // Откатываем глобальный счетчик сэмплов назад

          sample_counter--;
          // Зануляем указатель в массиве, чтобы setup_auto_mute и другие методы туда не совались
          a_samples[sample_counter] = nullptr;
          // Удаляем объект из памяти (если add_sample выделяет его через new)
          delete temp_sample;
          temp_sample = nullptr;
         };


    //read params

      temp_sample->name = item_sample.attribute ("name").value();
      std::string str_note = item_sample.attribute ("note").value();
    //  std::cout << "DEBUG: Assigned name to sample = [" << temp_sample->name << "]" << std::endl;

      if (! str_note.empty())
         {
      //  temp_sample->mapped_note = std::stoi (str_note);
          temp_sample->mapped_note = std::stoi (str_note);
          temp_sample->mapped_note = (temp_sample->mapped_note >= 0 && temp_sample->mapped_note < 128) ? temp_sample->mapped_note : 0;

          map_samples[temp_sample->mapped_note] = temp_sample;
      // std::cout << "MIDI note " << v_samples.back()->mapped_note << " is mapped\n";
          has_mapping = true;
         }

      std::string str_mute_group = item_sample.attribute ("mute_group").value();
      if (! str_mute_group.empty())
         {
          temp_sample->mute_group = std::stoi (str_mute_group);
          mute_groups_auto = false;
         }


    std::string layer_index_mode = item_sample.attribute ("layer_index_mode").value();

    //   std::cout << "layer_index_mode" << layer_index_mode << std::endl;

    temp_sample->layer_index_mode = LAYER_INDEX_MODE_VEL; //default

    if (layer_index_mode == "rnd")
      temp_sample->layer_index_mode = LAYER_INDEX_MODE_RND;

    if (layer_index_mode == "robin")
      temp_sample->layer_index_mode = LAYER_INDEX_MODE_ROBIN;

    if (layer_index_mode == "no_velocity")
      temp_sample->layer_index_mode = LAYER_INDEX_MODE_NOVELOCITY;

    if (layer_index_mode == "alt")
      temp_sample->layer_index_mode = LAYER_INDEX_MODE_ALT;

    std::string reverse_order_mode = item_sample.attribute ("reverse_order_mode").value();
    if (reverse_order_mode == "1" || reverse_order_mode == "on")
      temp_sample->reverse_order_mode = true;

    std::string show_instrument_name_for_alts = item_sample.attribute ("show_instrument_name_for_alts").value();
    if (show_instrument_name_for_alts == "1" || show_instrument_name_for_alts == "on")
      temp_sample->show_instrument_name_for_alts = true;




    //load samples


    // std::cout << "fname" << fname << std::endl;

    //       size_t check_for_list = fname.find (",");
    bool check_for_txt = false;

    bool check_for_synpak = false;



    bool check_for_dir = false; //is dir insead of file, file list or txt-file?

    if (fname.find (".") == std::string::npos) //is directory?
    {
      if (is_directory_safe (kit_dir + "/" + fname))
      {
        check_for_dir = true;
        check_for_txt = false;
      }
    }

    if (fname.find (".txt") != std::string::npos)
    {
      check_for_txt = true;
      check_for_dir = false;
    }

    if (fname.find (".synpak") != std::string::npos)
    {
      check_for_txt = false;
      check_for_dir = false;
      check_for_synpak = true;
    }



    //    if ((check_for_list != string::npos) || check_for_txt || check_for_dir || check_for_synpak)
    //больше чем один слой на сэмпл

    std::vector <std::string> v_fnames;

    // BEGIN CHECK FOR DIR
    if (check_for_dir) //читаем список файлов из директории
    {
      if  (! file_exists (kit_dir + "/" + fname))
      {
        cancel_sample_loading();
        continue;
      }

      v_fnames = get_audio_files_list (kit_dir + "/" + fname);

      if (v_fnames.empty())
      {
        cancel_sample_loading();
        continue;
      }

      std::sort (v_fnames.begin(), v_fnames.end());


      if (temp_sample->reverse_order_mode)
        std::reverse (v_fnames.begin(), v_fnames.end());
    }
    // END CHECK FOR DIR

    else// BEGIN CHECK FOR TXT
      if (check_for_txt) //читаем список файлов из текстового файла
      {
        //нет текстового файла? охрана отмена!
        if (! file_exists (kit_dir + "/" + fname))
        {
          cancel_sample_loading();
          continue;
        }

        std::string file_data = string_file_load (kit_dir + "/" + fname);
        v_fnames = split_string_to_vector (file_data, "\n", false);
      } // END CHECK FOR DIR
      else
        if (check_for_synpak)
          // BEGIN CHECK FOR SYNPAK
        {
          //есть ли файл с синпаком? нет? охрана отмена
          if (! file_exists (kit_dir + "/" + fname))
          {
            cancel_sample_loading();
            continue;
          }

          std::string file_content = string_file_load (kit_dir + "/" + fname);
          v_fnames = split_string_to_vector (file_content, "\n", false);
        }
        // END CHECK FOR SYNPAK
        else// BEGIN JUST COMMA SEPARATED LIST
          //читаем список файлов прямо из элемента
          v_fnames = split_string_to_vector (fname, ",", false);

    // END JUST COMMA SEPARATED LIST

    //список файлов/патчей пустой? охрана отмена
    if (v_fnames.size() == 0)
    {
      cancel_sample_loading();
      continue;
    }

    if (v_fnames.size() > 128)
      v_fnames.resize (128);

    //тут у нас уже гарантированно больше нуля элементов v_fnames

    //если просто элементы через запятые
    if (! check_for_txt && ! check_for_dir && ! check_for_synpak)
      for (auto f: v_fnames)
      {

        //формируем полный путь
        std::string filename = kit_dir + "/" + f;

       // std::cout << "HERE WE ARE: " << filename << "\n";


        if (file_exists (filename))
        {
          //std::cout << "YEAH\n";

          temp_sample->add_layer();
          temp_sample->v_layers.back()->load (filename.c_str());
        }
      }
      else //v_fnames взяты из текстового файла или из каталога либо из синпака
        for (auto f: v_fnames)
        {
          #if !defined(__APPLE__)
          // non-macOS: use std::filesystem if available
          std::filesystem::path pt (kit_dir + "/" + fname); // full path for samples.txt
          std::string fpath = pt.parent_path().string();    // get path with dirs only
          std::string filename = fpath + "/" + f;           // full path to each sample

          if (check_for_dir)
            filename = kit_dir + "/" + fname + "/" + f;

          if (check_for_synpak)
            filename = f;

          //   std::cout << "filename: " << filename << "\n";

          #else

          //FIXME: В ТОПКУ МАК! ТУТ НАДО МНОГО ПЕРЕПИСАТЬ
          // macOS (or when std::filesystem::path is unavailable): use string operations
          std::string samples_txt_full = kit_dir + "/" + fname; // full path to samples.txt
          std::string fpath = parent_path_of (samples_txt_full); // parent dir without std::filesystem
          std::string filename = fpath.empty() ? (kit_dir + "/" + f) : (fpath + "/" + f);

          #endif

          //

          if (file_exists (filename))
          {
            temp_sample->add_layer();

            if (check_for_synpak)
            {

              temp_sample->v_layers.back()->load_formula (filename.c_str());
              temp_sample->v_layers.back()->is_formula = true;
              temp_sample->check_for_synpak = true;
            }
            else
              temp_sample->v_layers.back()->load (filename.c_str());
          }
          /* else //ОХРАНА ОТМЕНА!
           *                    {
           *                      cancel_sample_loading();
           *                      continue;
        }*/
        }

        //но что если тут мы не загрузили слои?
        //FIXME: нет же проверки

        if (temp_sample)
          if (temp_sample->v_layers.size() > 0)
          {
            float part_size = (float) 1 / temp_sample->v_layers.size();

            int uint_part_size = 127 / temp_sample->v_layers.size();

            CDrumLayer *l = 0;
            //evaluate min and max velocities by the file position in the vector

            for (size_t i = 0; i < temp_sample->v_layers.size(); i++)
            {
              l = temp_sample->v_layers[i];

              float segment_start = part_size * i;
              float segment_end = part_size * (i + 1) - 0.001f;

              l->min = segment_start; //for Hydrogen
              l->max = segment_end;   //for Hydrogen

              l->umin = uint_part_size * i;  //Labooh/SFZ
              l->umax = uint_part_size * i + uint_part_size - 1; //Labooh/SFZ
            }

            if (l)  //for last layer
            {
              l->umax = 127;
              l->max = 1.0f;
            }
          }

          // BEGIN FIX: guard against samples with empty v_layers
          // Если после всех попыток загрузки у сэмпла так и не появилось ни одного слоя,
          // откатываем его, чтобы он не попал в a_samples и не привёл к крашу
          // при обращении к v_layers[0] / v_layers.back() в коде UI и плеера.
          if (! temp_sample || temp_sample->v_layers.empty())
          {
            cancel_sample_loading();
            continue;
          }
          // END FIX: guard against samples with empty v_layers

  }


  std::string kitimg = kit_dir + "/image.jpg";

  if (! file_exists (kitimg))
    kitimg = kit_dir + "/image.png";

  if (file_exists (kitimg))
    image_fname = kitimg;

  loaded = true;

}

void CDrumKit::load_labooh_xml2 (const std::string &data)
{
 // std::cout << "void CDrumKit::load_labooh_xml (const std::string &data)\n";
  
  if (data.empty())
      return;

  size_t sep_pos = kit_dir.rfind (DIR_SEPARATOR);
  kit_name = kit_dir.substr (sep_pos + 1);
 
  kit_type = KIT_TYPE_DRUMLABOOH;

  pugi::xml_document doc;

 // cout << "loading kit: " << fname << endl;
  //cout << "source: " << source << endl;

  pugi::xml_parse_result result = doc.load_buffer (data.c_str(), data.size());

  if (! result)
     return;
  
   pugi::xml_node samples = doc.child ("root");

 //  std::string str_kit_type = samples.attribute ("type").value();
   //if (str_kit_type == "alt")
     // kit_type = KIT_TYPE_ALTDRUMLABOOH;  
     
  
   for (pugi::xml_node item_sample = samples.first_child(); item_sample; item_sample = item_sample.next_sibling())
       {
       // std::cout << item_sample.text().as_string() << std::endl;
        
       if (sample_counter == MAX_SAMPLES) //WE DON'T LOAD MORE THAN 36 SAMPLES
           break;
        
         //load samples

         std::string fname = item_sample.text().as_string(); //file name[s]

        fname = trim (fname);

        if (fname.empty())
           continue;
//////

       //std::cout << "item_sample " << item_sample.attribute("Filename").value() << "\n";
       temp_sample = add_sample (sample_counter++);

       auto cancel_sample_loading = [&]()
                                         {
                                          // Удаляем маппинг ноты, если он успел прописаться
                                          if (! item_sample.attribute("note").empty())
                                             {
                                              int note = std::stoi (item_sample.attribute ("note").value());
                                              //map_samples.erase (note);

                                              if (note >= 0 && note < 128)
                                                  map_samples[note] = nullptr;

                                              // Если после удаления маппингов не осталось —
                                              // сбрасываем флаг, иначе он останется true при пустом map_samples

                                              has_mapping = false;

                                              for (int i = 0; i < 128; ++i)
                                                 {
                                                 if (map_samples[i] != nullptr)
                                                 {
                                                   has_mapping = true;
                                                   break;
                                                 }
                                               }
                                             }
                                          // Откатываем глобальный счетчик сэмплов назад

                                         sample_counter--;
                                         // Зануляем указатель в массиве, чтобы setup_auto_mute и другие методы туда не совались
                                         a_samples[sample_counter] = nullptr;
                                         // Удаляем объект из памяти (если add_sample выделяет его через new)
                                         delete temp_sample;
                                         temp_sample = nullptr;
                                        };

       
       //read params

       temp_sample->name = item_sample.attribute ("name").value(); 
       std::string str_note = item_sample.attribute ("note").value(); 
       
    //  std::cout << "DEBUG: Assigned name to sample = [" << temp_sample->name << "]" << std::endl;

       if (! str_note.empty())
          { 
           temp_sample->mapped_note = std::stoi (str_note);
           temp_sample->mapped_note = (temp_sample->mapped_note >= 0 && temp_sample->mapped_note < 128) ? temp_sample->mapped_note : 0;

           map_samples[temp_sample->mapped_note] = temp_sample;
                // std::cout << "MIDI note " << v_samples.back()->mapped_note << " is mapped\n";
           has_mapping = true;
          } 
  
       std::string str_mute_group = item_sample.attribute ("mute_group").value(); 
       if (! str_mute_group.empty())
          {
           temp_sample->mute_group = std::stoi (str_mute_group);
           mute_groups_auto = false;
          } 
       
    
       std::string layer_index_mode = item_sample.attribute ("layer_index_mode").value(); 

    //   std::cout << "layer_index_mode" << layer_index_mode << std::endl;

       temp_sample->layer_index_mode = LAYER_INDEX_MODE_VEL; //default
       
       if (layer_index_mode == "rnd")
           temp_sample->layer_index_mode = LAYER_INDEX_MODE_RND; 

       if (layer_index_mode == "robin")
           temp_sample->layer_index_mode = LAYER_INDEX_MODE_ROBIN; 

       if (layer_index_mode == "no_velocity")
           temp_sample->layer_index_mode = LAYER_INDEX_MODE_NOVELOCITY; 

       if (layer_index_mode == "alt")
          temp_sample->layer_index_mode = LAYER_INDEX_MODE_ALT; 
       
       std::string reverse_order_mode = item_sample.attribute ("reverse_order_mode").value();
       if (reverse_order_mode == "1" || reverse_order_mode == "on")
           temp_sample->reverse_order_mode = true;

       std::string show_instrument_name_for_alts = item_sample.attribute ("show_instrument_name_for_alts").value();
       if (show_instrument_name_for_alts == "1" || show_instrument_name_for_alts == "on")
          temp_sample->show_instrument_name_for_alts = true;




       //load samples

       
      // std::cout << "fname" << fname << std::endl;

//       size_t check_for_list = fname.find (",");
       bool check_for_txt = false;

       bool check_for_synpak = false;



       bool check_for_dir = false; //is dir insead of file, file list or txt-file?

       if (fname.find (".") == std::string::npos) //is directory?
          {
           if (is_directory_safe (kit_dir + "/" + fname))
              {
               check_for_dir = true;
               check_for_txt = false;
              }
          }

       if (fname.find (".txt") != std::string::npos)
          {
            check_for_txt = true;
            check_for_dir = false;
          }

      if (fname.find (".synpak") != std::string::npos)
          {
            check_for_txt = false;
            check_for_dir = false;
            check_for_synpak = true;
          }



   //    if ((check_for_list != string::npos) || check_for_txt || check_for_dir || check_for_synpak)
       //больше чем один слой на сэмпл

       std::vector <std::string> v_fnames;

       // BEGIN CHECK FOR DIR
       if (check_for_dir) //читаем список файлов из директории
          {
           if  (! file_exists (kit_dir + "/" + fname))
               {
                cancel_sample_loading();
                continue;
               }

           v_fnames = get_audio_files_list (kit_dir + "/" + fname);

           if (v_fnames.empty())
              {
               cancel_sample_loading();
               continue;
              }

           std::sort (v_fnames.begin(), v_fnames.end());


           if (temp_sample->reverse_order_mode)
              std::reverse (v_fnames.begin(), v_fnames.end());
          }
         // END CHECK FOR DIR

       else// BEGIN CHECK FOR TXT
       if (check_for_txt) //читаем список файлов из текстового файла
          {
           //нет текстового файла? охрана отмена!
           if (! file_exists (kit_dir + "/" + fname))
              {
               cancel_sample_loading();
               continue;
              }

           std::string file_data = string_file_load (kit_dir + "/" + fname);
           v_fnames = split_string_to_vector (file_data, "\n", false);
          } // END CHECK FOR DIR
       else
       if (check_for_synpak)
          // BEGIN CHECK FOR SYNPAK
          {
           //есть ли файл с синпаком? нет? охрана отмена
           if (! file_exists (kit_dir + "/" + fname))
              {
               cancel_sample_loading();
               continue;
              }

           std::string file_content = string_file_load (kit_dir + "/" + fname);
           v_fnames = split_string_to_vector (file_content, "\n", false);
          }
          // END CHECK FOR SYNPAK
      else// BEGIN JUST COMMA SEPARATED LIST
             //читаем список файлов прямо из элемента
            v_fnames = split_string_to_vector (fname, ",", false);
             
            // END JUST COMMA SEPARATED LIST

      //список файлов/патчей пустой? охрана отмена
      if (v_fnames.size() == 0)
         {
          cancel_sample_loading();
          continue;
         }
             
      if (v_fnames.size() > 128)
         v_fnames.resize (128);

      //тут у нас уже гарантированно больше нуля элементов v_fnames

      //если просто элементы через запятые
      if (! check_for_txt && ! check_for_dir && ! check_for_synpak)
          for (auto f: v_fnames)
              {

               //формируем полный путь
               std::string filename = kit_dir + "/" + f;

              // std::cout << "HERE WE ARE: " << filename << "\n";


               if (file_exists (filename))
                  {
                //   std::cout << "YEAH\n";

                   temp_sample->add_layer();
                   temp_sample->v_layers.back()->load (filename.c_str());
                  }
              }
           else //v_fnames взяты из текстового файла или из каталога либо из синпака
               for (auto f: v_fnames)
                   {
                    #if !defined(__APPLE__)
                    // non-macOS: use std::filesystem if available
                    std::filesystem::path pt (kit_dir + "/" + fname); // full path for samples.txt
                    std::string fpath = pt.parent_path().string();    // get path with dirs only
                    std::string filename = fpath + "/" + f;           // full path to each sample

                    if (check_for_dir)
                        filename = kit_dir + "/" + fname + "/" + f;

                     if (check_for_synpak)
                        filename = f;

                  //   std::cout << "filename: " << filename << "\n";

                    #else

                    //FIXME: В ТОПКУ МАК! ТУТ НАДО МНОГО ПЕРЕПИСАТЬ
                   // macOS (or when std::filesystem::path is unavailable): use string operations
                    std::string samples_txt_full = kit_dir + "/" + fname; // full path to samples.txt
                    std::string fpath = parent_path_of (samples_txt_full); // parent dir without std::filesystem
                    std::string filename = fpath.empty() ? (kit_dir + "/" + f) : (fpath + "/" + f);

                   #endif

                  //

                   if (file_exists (filename))
                      {
                       temp_sample->add_layer();

                       if (check_for_synpak)
                         {

                           temp_sample->v_layers.back()->load_formula (filename.c_str());
                           temp_sample->v_layers.back()->is_formula = true;
                           temp_sample->check_for_synpak = true;
                         }
                       else
                           temp_sample->v_layers.back()->load (filename.c_str());
                      }
                  /* else //ОХРАНА ОТМЕНА!
                     {
                       cancel_sample_loading();
                       continue;
                     }*/
                  }

           //но что если тут мы не загрузили слои?
           //FIXME: нет же проверки

           if (temp_sample)
                           if (temp_sample->v_layers.size() > 0)
                              {
                               float part_size = (float) 1 / temp_sample->v_layers.size();
             
                               int uint_part_size = 127 / temp_sample->v_layers.size();
             
                               CDrumLayer *l = 0;
                               //evaluate min and max velocities by the file position in the vector
             
                               for (size_t i = 0; i < temp_sample->v_layers.size(); i++)
                                   {
                                    l = temp_sample->v_layers[i];

                                    float segment_start = part_size * i;
                                    float segment_end = part_size * (i + 1) - 0.001f;

                                    l->min = segment_start; //for Hydrogen
                                    l->max = segment_end;   //for Hydrogen
                  
                                    l->umin = uint_part_size * i;  //Labooh/SFZ
                                    l->umax = uint_part_size * i + uint_part_size - 1; //Labooh/SFZ
                                   }

                              if (l)  //for last layer
                                 {
                                  l->umax = 127;
                                  l->max = 1.0f;
                                 }
                             }


        }
      
      
  std::string kitimg = kit_dir + "/image.jpg";

  if (! file_exists (kitimg))
      kitimg = kit_dir + "/image.png";

  if (file_exists (kitimg))
      image_fname = kitimg;
  
  loaded = true;

}


void CDrumKit::load_directory (const std::string &path)
{
//  std::cout << "void CDrumKit::load_labooh_xml (const std::string &data)\n";
  
  if (path.empty())
      return;

  //size_t sep_pos = kit_dir.rfind (DIR_SEPARATOR);
   
  kit_dir = path;
   
  kit_name = get_last_part (path);
 
  is_dir_kit = true;
 
  std::vector<std::string> instrument_dirs = get_directories (path); 

  if (instrument_dirs.size() == 0)
      return;
  
  if (instrument_dirs.size() > 36)
      instrument_dirs.resize (36);
   
   
  std::vector <std::string> extensions = {".wav", ".aiff", ".aif", ".flac", ".mp3", ".ogg", ".syn"};
 
  
  for (size_t i = 0; i < instrument_dirs.size(); i++)
      {
       if (sample_counter == MAX_SAMPLES) //WE DON'T LOAD MORE THAN 36 SAMPLES
           break;
          
       std::string directory = instrument_dirs[i];
       
       std::vector<std::string> v_fnames = get_files_with_extensions (directory, extensions);
       
       if (v_fnames.size() == 0)
           continue;
         
       if (v_fnames.size() > 127)
           v_fnames.resize (127);
         
        
       temp_sample = add_sample (sample_counter++);
       temp_sample->name = get_last_part (directory);
       temp_sample->layer_index_mode = LAYER_INDEX_MODE_ALT;
              
       for (size_t j = 0; j < v_fnames.size(); j++)
           {
            std::string fname = v_fnames.at(j); 
            
            if (file_exists (fname))
               {
                temp_sample->add_layer();
                temp_sample->v_layers.back()->load (fname.c_str());
               }   
                
           } 
       }

      
  std::string kitimg = kit_dir + "/image.jpg";

  if (! file_exists (kitimg))
      kitimg = kit_dir + "/image.png";

  if (file_exists (kitimg))
      image_fname = kitimg;
  
  loaded = true;
}



void CDrumKit::load_txt (const std::string &data)
{
 // cout << "void CDrumKit::load_txt (const std::string data)\n";

  if (data.empty())
      return;

  size_t sep_pos = kit_dir.rfind (DIR_SEPARATOR);
  kit_name = kit_dir.substr (sep_pos + 1);

  kit_type = KIT_TYPE_DRUMLABOOH;
  
  std::stringstream st (data);
  std::string line;

  while (getline (st, line))
        {
         if (line.empty())
            continue;

         if (sample_counter == MAX_SAMPLES) //WE DON'T LOAD MORE THAN 36 SAMPLES
            break;

         size_t pos = line.find ("=");

         if (pos == std::string::npos)
             continue;

         if (pos > line.size())
             continue;


         std::string sample_name = line.substr (0, pos);
         std::string fname = line.substr (pos + 1, line.size() - pos);

         if (fname.empty())
            continue;
          
         //scan sample_name for []
         //if yes, take all between [] as the MIDI note number,
         //add to map_samples 
         //and delete [] with its contents 
        
         std::string str_note = get_part (sample_name);
         
       //  std::cout << "str_note:" << str_note << std::endl;
         size_t check_for_list = fname.find (",");
         
         bool check_for_rnd = false;
         bool check_for_robin = false;
         bool check_for_novelocity = false;
  //       bool check_for_random_noice = false;
         bool check_for_txt = false;
                  
         if (fname.find (".txt") != std::string::npos)
             check_for_txt = true;
         
         if (sample_name.rfind ("*", 0) == 0) 
            { 
             check_for_rnd = true; 
             sample_name.erase (0, 1);
            } 
            
         if (sample_name.rfind (">", 0) == 0) 
            { 
             check_for_robin = true; 
             sample_name.erase (0, 1);
            } 
    
         if (sample_name.rfind ("^", 0) == 0) 
            { 
             check_for_novelocity = true; 
             sample_name.erase (0, 1);
            } 

            
         if ((check_for_list != std::string::npos) || check_for_txt)
            {
             std::vector <std::string> v_fnames;
             
             if (check_for_txt)
                {
                 std::string file_data = string_file_load (kit_dir + "/" + fname);
                 v_fnames = split_string_to_vector (file_data, "\n", false);
                }
             else
                 v_fnames = split_string_to_vector (fname, ",", false);
             
             if (v_fnames.size() == 0)
                continue;

             temp_sample = add_sample (sample_counter++);
             temp_sample->name = sample_name;
             
             if (! str_note.empty())
                {
                 temp_sample->mapped_note = std::stoi (str_note);
                 temp_sample->mapped_note = (temp_sample->mapped_note >= 0 && temp_sample->mapped_note < 128) ? temp_sample->mapped_note : 0;
                 map_samples[temp_sample->mapped_note] = temp_sample;
                // std::cout << "MIDI note " << v_samples.back()->mapped_note << " is mapped\n";
                 has_mapping = true;
                } 
         
             temp_sample->layer_index_mode = LAYER_INDEX_MODE_VEL; //default
         
             if (check_for_rnd)
                 temp_sample->layer_index_mode = LAYER_INDEX_MODE_RND; 
              
             if (check_for_robin)
                 temp_sample->layer_index_mode = LAYER_INDEX_MODE_ROBIN; 

             if (check_for_novelocity)
                 temp_sample->layer_index_mode = LAYER_INDEX_MODE_NOVELOCITY; 

             if (! check_for_txt) 
             for (auto f: v_fnames)
                 {
                  std::string filename = kit_dir + "/" + f;
                  temp_sample->add_layer();

                  if (file_exists (filename))
                      temp_sample->v_layers.back()->load (filename.c_str());
                 }
             else   
             for (auto f: v_fnames)
                 {
                  std::filesystem::path pt (kit_dir + "/" + fname); //full path for samples.txt
 
                  std::string fpath = pt.parent_path().string();  //get path with dirs only
                  std::string filename = fpath + "/" + f; // get full path to filename of the each sample
                  temp_sample->add_layer();

                  if (file_exists (filename))
                      temp_sample->v_layers.back()->load (filename.c_str());
                 }
                 

             float part_size = (float) 1 / temp_sample->v_layers.size();
             
             int uint_part_size = 127 / temp_sample->v_layers.size();
             
             CDrumLayer *l;
              //evaluate min and max velocities by the file position in the vector
             
             for (size_t i = 0; i < temp_sample->v_layers.size(); i++)
                 {
                  l = temp_sample->v_layers[i];

                  float segment_start = part_size * i;
                  float segment_end = part_size * (i + 1) - 0.001f;

//                  std::cout << "l->min: " << l->min << std::endl;
//                  std::cout << "l->max: " << l->max << std::endl;

                  l->min = segment_start; //for Hydrogen
                  l->max = segment_end;   //for Hydrogen
                  
                  l->umin = uint_part_size * i;  //Labooh/SFZ
                  l->umax = uint_part_size * i + uint_part_size - 1; //Labooh/SFZ
                  
//                  std::cout << "l->umin: " << l->umin << std::endl;
//                  std::cout << "l->umax: " << l->umax << std::endl;
                 }

             l->umax = 127;    
             l->max = 1.0f;
            }
         else //ONE LAYER PER SAMPLE
             {
              std::string filename = kit_dir + "/" + fname;

              temp_sample = add_sample (sample_counter++);
              temp_sample->name = sample_name;
              temp_sample->add_layer(); //add default layer

              if (file_exists (filename))
                 {
                  temp_sample->v_layers.back()->load (filename.c_str());
                  if (! str_note.empty())
                     {
                      temp_sample->mapped_note = std::stoi (str_note);
                      temp_sample->mapped_note = (temp_sample->mapped_note >= 0 && temp_sample->mapped_note < 128) ? temp_sample->mapped_note : 0;
                      map_samples[temp_sample->mapped_note] = temp_sample;
                    //  std::cout << "MIDI note " << v_samples.back()->mapped_note << " is mapped\n";
                      has_mapping = true;
                     } 
                 } 
             }
        }

  std::string kitimg = kit_dir + "/image.jpg";

  if (! file_exists (kitimg))
      kitimg = kit_dir + "/image.png";

  if (file_exists (kitimg))
      image_fname = kitimg;
  
  loaded = true;
}


void CDrumKit::load_qtxt (const std::string &data)
{
  if (data.empty())
      return;

  size_t i = kit_dir.rfind (DIR_SEPARATOR);
  kit_name = kit_dir.substr (i + 1);

  kit_type = KIT_TYPE_QDRUMLABOOH;
  
  std::stringstream st (data);
  std::string line;

  while (getline (st, line))
        {
        //  std::cout << "line:" << line << std::endl;
         
         if (line.empty())
            continue;

         if (sample_counter == MAX_SAMPLES) //WE DON'T LOAD MORE THAN 36 SAMPLES
            break;
         
         if (line.rfind ("#EMPTY", 0) == 0)
            {
             sample_counter++;
             continue;
            } 

          
         size_t pos = line.find ("=");

         if (pos == std::string::npos)
             continue;

         if (pos > line.size())
             continue;


         std::string sample_name = line.substr (0, pos);
         std::string fname = line.substr (pos + 1, line.size() - pos);
         
         if (fname.empty())
             continue;
         
          //ONE LAYER PER SAMPLE
          
         //is path absolute? 
          
          std::filesystem::path path (fname);
          
          std::string filename; //final name
         
          if (path.is_absolute())
              filename = fname; //absolute!
          else   
              filename = kit_dir + "/" + fname;

          temp_sample = add_sample (sample_counter++);

          temp_sample->name = sample_name;

          temp_sample->add_layer(); //add default layer

          if (file_exists (filename))
              temp_sample->v_layers.back()->load (filename.c_str());
        }

  std::string kitimg = kit_dir + "/image.jpg";

  if (! file_exists (kitimg))
      kitimg = kit_dir + "/image.png";

  if (file_exists (kitimg))
      image_fname = kitimg;
  
  
 // std::cout << " kit_type: " << kit_type << std::endl;
  
  loaded = true;
}


std::string guess_sample_name (const std::string &raw)
{
  std::string base_filename = raw.substr(raw.find_last_of("/\\") + 1);
  std::string::size_type const p(base_filename.find_last_of('.'));
  std::string file_without_extension = base_filename .substr (0, p);

  std::string t = file_without_extension;
  
  return t;
}


// trim from right
inline std::string& rtrim (std::string &s, const char *t = " \t\n\r\f\v")
{
  s.erase (s.find_last_not_of (t) + 1);
  return s;
}

//ПЕРЕПРОВЕРИТЬ КАК РАБОТАЕТ!!!
/*
std::string get_parameter_from_line (const std::string &line, const std::string &key)
{
  std::string result;
  
  std::string str_to_find = key + "=";
  
  //cout << "str_to_find: " << str_to_find << std::endl;
  
  
  size_t pos = line.find (str_to_find);
  if (pos != string::npos)
     {
      pos += str_to_find.length(); 
      
      size_t end = line.find (" ", pos);
      
      if (end != string::npos)
          result = line.substr (pos, end - pos);
      else
      end = line.find ("\n", pos);  //БЫЛА РЕДЕКЛАРАЦИЯ И РАБОТАЛО ((((
      
      if (end != string::npos)
          result = line.substr (pos, end - pos);
      else
          //копируем от pos до конца строки
          result = line.substr (pos, line.size() - pos);
     }
     
  //std::cout << key << ": " << result << std::endl;  
     
  return result;   
}
*/

std::string get_parameter_from_line (const std::string &line, const std::string &key)
{
  std::string result;
  std::string str_to_find = key + "=";
  size_t pos = 0;

  // Ищем "key=", но только на границе слова:
  // либо в начале строки, либо после пробела/таба/CR/LF.
  while (pos < line.size())
  {
    pos = line.find (str_to_find, pos);
    if (pos == std::string::npos)
      return result;  // не нашли — возвращаем пустую строку

      // Проверка границы: перед "key=" должен быть пробел или начало строки.
      if (pos == 0 || std::isspace (static_cast<unsigned char>(line[pos - 1])))
        break;

    // Иначе это "key=" внутри другого слова (например, "lokey="),
    // продолжаем поиск со следующей позиции.
    pos += str_to_find.size();
  }

  // Если дошли до конца строки, ничего не нашли
  if (pos >= line.size())
    return result;

  pos += str_to_find.length();

  // Ищем первый разделитель: пробел, таб, \r, \n
  size_t end = line.find_first_of (" \t\r\n", pos);

  if (end == std::string::npos)
    result = line.substr (pos);        // до конца строки
    else
      result = line.substr (pos, end - pos);

  return result;
}


std::string sfz_extract_sample_filename (const std::string &line)
{
  std::string result;

  std::string ext;
  std::string pattern = "sample=";
  
  size_t start_pos = line.find (pattern);
  if (start_pos == std::string::npos)
      return result;
    
  ext = ".wav";
  size_t end_pos = line.find (ext);
  
  if (end_pos == std::string::npos)
     {
      ext = ".flac";
      if (end_pos == std::string::npos)
         {
          ext = ".aif"; //aiff too
          end_pos = line.find (ext);
          if (end_pos == std::string::npos)
            {
             ext = ".ogg";
             end_pos = line.find (ext);
             if (end_pos == std::string::npos)
                {
                 ext = ".mp3";
                 end_pos = line.find (ext);
                }
            }
         }
     }
    

  if (end_pos != std::string::npos)
     result = line.substr (start_pos + pattern.size(), end_pos + ext.size());
  
  return result;
}

/*
void CDrumKit::load_sfz (const std::string &data)
{
  std::cout << "void CDrumKit::load_sfz (const std::string data)\n";

  if (data.empty())
      return;

  map_samples.clear();

  kit_type = KIT_TYPE_SFZ;

  //change crlf in data to lf

  std::string temp_data = string_replace_all (data, "\r\n", "\n");
  temp_data = string_replace_all (data, "\\", "/");


  size_t sep_pos = kit_dir.rfind ("/");
  kit_name = kit_dir.substr (sep_pos + 1);

  std::string sfz_default_path;

  std::vector <std::string> t_str = split_string_to_vector (temp_data, "\n", false);
  std::cout << "t_str.size()" << t_str.size() << "\n";

    //std::vector <std::string> v_str;

  //std::cout << "v_str.size()" << v_str.size() << "\n";

  std::string line;

//temp vars

  std::string fname;
  std::string just_name;
  int key = -1;
  int umin = 0;
  int umax = 0;
  int offset = 0;
  int mute_group = -1;

  sample_counter = 0;

  bool region_scope = false;

  size_t line_index = -1;

  while (line_index != t_str.size())
        {
         line_index++;

         std::cout << "index: " << line_index << "\n";

         if (line_index == t_str.size())
            break;

         line = t_str.at(line_index);
         cout << "PARSE LINE: " << line << std::endl;

         if (line.empty())
            continue;

         if (line.find ("//") != string::npos) //skip the comment
            continue;

         if (line.find ("<region>") != string::npos)
            region_scope = true;

           //начинаем читать параметры
           //default_path

         std::string temp_sfz_default_path = get_parameter_from_line (line, "default_path");

         if (! temp_sfz_default_path.empty())
            sfz_default_path = string_replace_all (temp_sfz_default_path, "\\", "/");

           //offset

         std::string str_offset = get_parameter_from_line (line, "offset");
          //cout << "str_offset: " << str_offset << std::endl;

         if (! str_offset.empty())
            offset = std::stoi (str_offset);

         //key:
         std::string str_key = get_parameter_from_line (line, "key");
        //cout << "str_key: " << str_key << std::endl;

         if (! str_key.empty())
            key = std::stoi (str_key);

         //таким образом key может быть -1 только с самого начала
         //пустое key не присваивается

         std::string str_mute_group = get_parameter_from_line (line, "off_by");
        //cout << "str_mute_group: " << str_mute_group << std::endl;

         if (! str_mute_group.empty())
            {
             mute_group = std::stoi (str_mute_group);
             mute_groups_auto = false;
            }


         //читаем имя файла из sample

         std::string temp_file_just_name;


         if (line.find ("sample=") != string::npos)
            temp_file_just_name = sfz_extract_sample_filename (line);

           //не пусто?
         if (! temp_file_just_name.empty())
              {
               just_name = rtrim (temp_file_just_name); //remove trailing spaces if any
               fname = kit_dir + "/" + sfz_default_path + just_name; //составляем полное имя
              }


         //читаем параметры скорости
         std::string lovel = get_parameter_from_line (line, "lovel");
         std::string hivel = get_parameter_from_line (line, "hivel");

         if (! lovel.empty())
            umin = std::stoi (lovel);

         if (! hivel.empty())
            umax = std::stoi (hivel);


         //а что у нас в следующей строке?

         std::string next_line;
         if (line_index + 1 != t_str.size())
            next_line = t_str.at (line_index + 1);

          //if (region_scope) //BEGIN REGION SCOPE

         if (next_line.find ("<group>") != string::npos ||
             next_line.find ("<region>") != string::npos ||
             line_index + 1 == t_str.size()) //EOF
             if (region_scope) //BEGIN REGION SCOPE
                {
                 //cout << "-----region_scope-------\n";

                 //cout << "line: " << line << std::endl;

                 //is key exists at some samples?
                 //if (map_samples.count (key) > 0)
                 if (map_samples.find (key) != map_samples.end())
                    {
                     //  cout << "map_samples.count (key) > 0" << std::endl;
                     //cout << "key: " << key << " is found" << std::endl;
                     temp_sample = map_samples [key]; //если уже есть сэмпл с таким key, получаем
                    }
                 else
                     {
                      //cout << "created new sample at array pos: " << sample_counter << std::endl;
                      //cout << "mapped to key: " << key << std::endl;

                      temp_sample = add_sample (sample_counter++);
                      temp_sample->mapped_note = key;

     //               map_samples[key] = temp_sample;
                      map_samples.insert ({key, temp_sample});
                     }


                //added
                 if (temp_sample && mute_group != -1)
                     temp_sample->mute_group = mute_group;
                //end

                 if (temp_sample)
                     if (file_exists (fname))
                        {
                         std::cout << "loading to new layer: " << fname << std::endl;
                         temp_sample->add_layer();
                         temp_sample->v_layers.back()->load (fname.c_str(), offset);

                         temp_sample->v_layers.back()->umin = umin;
                         temp_sample->v_layers.back()->umax = umax;
                        }
                      //end if temp_sample

                           //cout << "exit from temp_sample != 0 \n";


                 region_scope = false; //reset state

                //key = -1;
                 umin = 0;
                 umax = 127;
                 offset = 0;

                 fname.clear();
                 just_name.clear();
                 temp_sample = 0;
                //cout << "------------\n";
                } //END REGION SCOPE = true

           } //end cycle





 //finalize

     for (size_t i = 0; i < MAX_SAMPLES; i++)
         {
          temp_sample = a_samples[i];

      //    cout << "i: " << i << endl;
//          cout << "temp_sample->name: " << temp_sample->name << endl;
          if (temp_sample)
          if (temp_sample->v_layers.size() > 0)
             {
   //           cout << "temp_sample.v_layers.size():" << temp_sample->v_layers.size() << std::endl;

          //   cout << "# " << i << " temp_sample->name: " << temp_sample->name << endl;
              temp_sample->name = guess_sample_name (temp_sample->v_layers[0]->file_name);
            }
      }


  loaded = true;
}
*/

//based of AI-generated code

void CDrumKit::load_sfz (const std::string &data)
{
//  std::cout << "void CDrumKit::load_sfz (const std::string data)\n";

  if (data.empty())
      return;

  //if (data.find ("lorand") != string::npos)
     //return; //we do not support such kit :(
    
   
       // В начале load_sfz, после проверки data.empty() и data.find("lorand")
       // (lorand уже проверяется, добавим остальные)
  if (data.find ("seq_position")     != std::string::npos ||
    data.find ("seq_length")       != std::string::npos ||
    data.find ("hirand")           != std::string::npos ||
    data.find ("lorand")           != std::string::npos ||
    data.find ("sw_last")          != std::string::npos ||
    data.find ("sw_lokey")         != std::string::npos ||
    data.find ("sw_hikey")         != std::string::npos ||
    data.find ("sw_previous")      != std::string::npos ||
    data.find ("sw_default")       != std::string::npos ||
    data.find ("pitch_keycenter")  != std::string::npos ||
    data.find ("lokey=")           != std::string::npos ||
    data.find ("hikey=")           != std::string::npos)
  {
    std::cout << "Unsupported SFZ: advanced features detected\n";
    return;
  }


  //map_samples.clear();
 
  kit_type = KIT_TYPE_SFZ;
  has_mapping = true;  
 
  //change crlf in data to lf
  
  std::string temp_data = string_replace_all (data, "\r\n", "\n");
  temp_data = string_replace_all (data, "\\", "/");
 
 
  size_t sep_pos = kit_dir.rfind ("/");
  kit_name = kit_dir.substr (sep_pos + 1);

  std::string sfz_default_path;
  
  std::vector <std::string> t_str = split_string_to_vector (temp_data, "\n", false);
  
  std::string line;

//temp vars
  
  std::string fname;
  std::string just_name;
  int key = -1;
  int umin = 0;
  int umax = 0;
  int offset = 0;
  int mute_group = -1;
  
  sample_counter = 0;
  
  bool region_scope = false;
  
  // A lambda to commit the parsed region data.
  // This avoids duplicating the save logic.
  auto commit_region = [&]()
       {
        if (! region_scope || fname.empty())
           return; // Nothing to commit

        // Find existing sample or create a new one

        if (key < 0 || key >= 128)
          return;

        if (map_samples[key] != nullptr)
           temp_sample = map_samples[key]; // Get existing sample
        else
            {
             temp_sample = add_sample(sample_counter++);
             temp_sample->mapped_note = key;
             map_samples [key] = temp_sample;
            }

        // Assign mute group if specified
        if (temp_sample && mute_group != -1)
           temp_sample->mute_group = mute_group;

        // Add the new layer if the file exists
        if (temp_sample && file_exists(fname))
           {
            //std::cout << "loading to new layer: " << fname << std::endl;
            temp_sample->add_layer();
            temp_sample->v_layers.back()->load(fname.c_str(), offset);
            temp_sample->v_layers.back()->umin = umin;
            temp_sample->v_layers.back()->umax = umax;
           }

         // Reset state for the next region
        region_scope = false;
        umin = 0;
        umax = 127;
        offset = 0;
        fname.clear();
        just_name.clear();
        temp_sample = 0;
        // Note: 'key' and 'mute_group' are intentionally not reset here
       // as they can be defined at a <group> level and apply to multiple regions.
      };


  for (const auto& current_line : t_str)
      {
       line = current_line;
       //cout << "PARSE LINE: " << line << std::endl;

       if (line.empty() || line.rfind ("//", 0) == 0)
           continue;

       // A new region or group marks the end of the previous one.
       if (line.find ("<region>") != std::string::npos || line.find ("<group>") != std::string::npos)
          {
           commit_region();
           region_scope = true;
          }

       if (! region_scope)
          continue; // Skip lines until we are in a region

       // Parse parameters from the current line
       std::string temp_sfz_default_path = get_parameter_from_line (line, "default_path");
       if (! temp_sfz_default_path.empty())
          sfz_default_path = string_replace_all(temp_sfz_default_path, "\\", "/");

       std::string str_offset = get_parameter_from_line (line, "offset");
       if (! str_offset.empty())
          offset = std::stoi(str_offset);

       std::string str_key = get_parameter_from_line (line, "key");
       if (! str_key.empty())
          key = std::stoi(str_key);

       std::string str_mute_group = get_parameter_from_line(line, "off_by");
       if (! str_mute_group.empty())
          {
           mute_group = std::stoi(str_mute_group);
           mute_groups_auto = false;
          }

       std::string temp_file_just_name;
       if (line.find ("sample=") != std::string::npos)
          temp_file_just_name = sfz_extract_sample_filename (line);

       if (! temp_file_just_name.empty())
          {
           just_name = rtrim (temp_file_just_name);
           fname = kit_dir + "/" + sfz_default_path + just_name;
          }

       std::string lovel = get_parameter_from_line (line, "lovel");
       if (! lovel.empty())
          umin = std::stoi(lovel);
    
       std::string hivel = get_parameter_from_line(line, "hivel");
       if (! hivel.empty())
          umax = std::stoi(hivel);
      }

  // After the loop, commit the very last region's data
  commit_region();                                                                 
 
 //finalize 
 
  for (size_t i = 0; i < MAX_SAMPLES; i++)
      {
       temp_sample = a_samples[i];
         
       if (temp_sample)
       if (temp_sample->v_layers.size() > 0)
           temp_sample->name = guess_sample_name (temp_sample->v_layers[0]->file_name); 
      }
  
  
  loaded = true;    
}


void CDrumKit::load_hydrogen (const std::string &data)
{
  
  kit_type = KIT_TYPE_HYDROGEN;

  pugi::xml_document doc;

 // cout << "loading kit: " << fname << endl;
  //cout << "source: " << source << endl;

  size_t r = data.find ("<layer>");
  if (r != std::string::npos)
      layers_supported = true;
   else
       layers_supported = false;


  std::string source = data;

  // ===== NEW: strip <info> =====
  size_t info_start = source.find ("<info>");
  if (info_start != std::string::npos)
  {
    size_t info_end = source.find ("</info>", info_start);
    if (info_end != std::string::npos)
    {
      source.erase (info_start, info_end - info_start + 7);
  //    std::cout << "[load_hydrogen] stripped <info>" << std::endl;
    }
  }
  // ===== END NEW =====


  //delete empty instruments
  //because we don't want parse them

  size_t idx_filename = source.rfind ("</filename>");
  size_t idx_instrument = source.find ("<instrument>", idx_filename);

  if (idx_instrument != std::string::npos)
  if (idx_instrument > idx_filename)
     //oops, we have empty instruments!
     {
      //первый пустой инструмент у нас уже есть, он находится по
      //idx_instrument

      //теперь найдем конец последнего
      size_t idx_instrument_end = source.rfind ("</instrument>");
      size_t sz_to_remove = idx_instrument_end - idx_instrument + 13;

      source = source.erase (idx_instrument, sz_to_remove);
     }


  pugi::xml_parse_result result = doc.load_buffer (source.c_str(), source.size());

  if (! result)
     return;

  CHydrogenXMLWalker walker (this);

  doc.traverse (walker);
  
  loaded = true;
}


void CDrumKit::load (const std::string &fname, int sample_rate)
{
//  if (! scan_mode)
  //   cout << "@@@@@@@@@@@@ void CDrumKit::load: " << fname << "samplerate: " << sample_rate << endl;

  if (fname.empty())
     return;
     
  auto start = std::chrono::high_resolution_clock::now();

  samplerate = sample_rate;

  std::string initial_fname = transform_kit_path_to_local (fname);
    
  //std::string filename = resolve_symlink (fname.c_str());
  std::string filename = resolve_symlink (initial_fname.c_str());

  //cout << "@@@@@@@@@@@@ void CDrumKit::load: " << filename << endl;

  
  kit_filename = filename;
  kit_dir = get_file_path (kit_filename);
  
  //FIXME: надо исследовать насколько они вааще нужны, эти кит дирз
  if (is_kit_dir (kit_filename))
     {
      //LOAD DIRECTORY

      load_directory (kit_filename);    

      load_actually();

      setup_auto_mute();
        
      auto stop = std::chrono::high_resolution_clock::now();
      //auto duration_msecs = chrono::duration_cast<chrono::milliseconds>(stop - start);
 
      load_duration_msecs = std::chrono::duration_cast<std::chrono::milliseconds>(stop - start).count();
      str_load_duration_msecs  = "Loaded, msecs: " + std::to_string (load_duration_msecs);

      return;
     }
   
  
  std::string source = string_file_load (kit_filename);
  if (source.empty())
     return;

  if (ends_with (kit_filename, "Audiophob/drumkit.xml")) //sorry! Drumlabooh crashes on Audiophob! Because of 25671__walter-odington__garage-city-snare-snappy.wav is aiff
     return;

   
  if (ends_with (kit_filename, "drumkit.labooh"))
     {
      load_labooh_xml (source);
      load_actually();

      setup_auto_mute();
      
      auto stop = std::chrono::high_resolution_clock::now();
  //auto duration_msecs = chrono::duration_cast<chrono::milliseconds>(stop - start);

      load_duration_msecs = std::chrono::duration_cast<std::chrono::milliseconds>(stop - start).count();
      str_load_duration_msecs = "Loaded, msecs: " + std::to_string (load_duration_msecs);

      return;
     }
  
  
  if (ends_with (kit_filename, "drumkit.txt"))
     {
      load_txt (source);

         load_actually();

      setup_auto_mute();
     
      auto stop = std::chrono::high_resolution_clock::now();
  //auto duration_msecs = chrono::duration_cast<chrono::milliseconds>(stop - start);

      load_duration_msecs = std::chrono::duration_cast<std::chrono::milliseconds>(stop - start).count();
      str_load_duration_msecs = "loaded at msecs: " + std::to_string (load_duration_msecs);

      return;
     }
     
     
  if (ends_with (kit_filename, "drumkitq.txt"))
     {
      load_qtxt (source);

      load_actually();

      setup_auto_mute();

      auto stop = std::chrono::high_resolution_clock::now();
  //auto duration_msecs = chrono::duration_cast<chrono::milliseconds>(stop - start);

      load_duration_msecs = std::chrono::duration_cast<std::chrono::milliseconds>(stop - start).count();
      str_load_duration_msecs = "loaded at msecs: " + std::to_string (load_duration_msecs);
  
      return;
     }
     

  if (ends_with (kit_filename, ".sfz"))
     {
      load_sfz (source);

         load_actually();

      setup_auto_mute();

      auto stop = std::chrono::high_resolution_clock::now();
  //auto duration_msecs = chrono::duration_cast<chrono::milliseconds>(stop - start);

      load_duration_msecs = std::chrono::duration_cast<std::chrono::milliseconds>(stop - start).count();
      str_load_duration_msecs = "loaded at msecs: " + std::to_string (load_duration_msecs);
  
      return;
     }

  //else Hydrogen format
  
  load_hydrogen (source);

     load_actually();

  setup_auto_mute();
  

  auto stop = std::chrono::high_resolution_clock::now();
  //auto duration_msecs = chrono::duration_cast<chrono::milliseconds>(stop - start);

  load_duration_msecs = std::chrono::duration_cast<std::chrono::milliseconds>(stop - start).count();
  str_load_duration_msecs  = "loaded at msecs: " + std::to_string (load_duration_msecs);
      
 // std::cout << "loaded at: " << duration_msecs.count() << " msecs" << std::endl;
  //seconds_counter_ev = duration_s.count();
 
}


CDrumKit::CDrumKit()
{
  init_synth_wavetables();

  mute_groups_auto = true;
  layers_supported = false;
  has_mapping = false;
  is_dir_kit = false;
  loaded = false;
  temp_sample = 0;
  sample_counter = 0;
  load_duration_msecs = 0;

  v_auto_mute_signatures.push_back ("hihat");
  v_auto_mute_signatures.push_back ("hat_");
  v_auto_mute_signatures.push_back ("open");
  v_auto_mute_signatures.push_back ("swish");
  v_auto_mute_signatures.push_back ("HHO");
  v_auto_mute_signatures.push_back ("close");
  v_auto_mute_signatures.push_back ("choke");
  v_auto_mute_signatures.push_back ("HHC");
  
  for (int i = 0; i < 36; i++)
      a_samples [i] = 0;
}


CDrumKit::~CDrumKit()
{
  for (size_t i = 0; i < 36; i++)
      {
       if (a_samples[i])
          delete a_samples[i];
      }
}


CDrumSample* CDrumKit::add_sample (size_t index)
{
  //std::cout << "CDrumKit::add_sample()\n";
  CDrumSample *s  = new CDrumSample (samplerate);
  //v_samples.push_back (s);
  s->slot_index = (int) index;

  a_samples [index] = s;
  return s;
}


size_t CDrumKit::total_samples_size()
{
  if (sample_counter == 0)
      return 0;
  
//  std::cout << "CDrumKit::total_samples_size() - 1\n";
  
  size_t result = 0; 
 
  for (size_t i = 0; i < 36; i++)
      { 
       CDrumSample *s = a_samples[i];
       
       if (! s)
          continue;
   
       if (s->v_layers.size() == 0)
          continue;
        
       //std::cout << "s->v_layers.size():" << s->v_layers.size() << std::endl; 
 
       for (size_t j = 0; j < s->v_layers.size(); j++)
           {
            juce::AudioBuffer <float> *audio_buffer = 0;
            audio_buffer = s->v_layers.at(j)->audio_buffer;
            
            if (audio_buffer)
               result += audio_buffer->getNumSamples(); 
          }
     }

//  std::cout << "CDrumKit::total_samples_size() - 2\n";
      
  return result * sizeof (float);    
}

/*
void CDrumKit::adapt() //used at Adapt button handler
{
  if (sample_counter == 0)
      return;
  
  if (kit_type != KIT_TYPE_DRUMLABOOH)
      return;
  
  if (is_dir_kit) 
     return; 
   
//  std::cout << "CDrumKit::total_samples_size() - 1\n";
 
  for (size_t i = 0; i < 36; i++)
      { 
       CDrumSample *s = a_samples[i];
       
       if (! s)
           continue; 
   
       if (s->v_layers.size() == 0)
          continue;
  
       for (size_t j = 0; j < s->v_layers.size(); j++)
           {
            CDrumLayer *layer = 0; 
            layer = s->v_layers.at(j);
            if (! layer)
                continue;

            if (! layer->is_formula)
            if (layer->audio_buffer)
               {
                juce::File fl (layer->file_name);
                
                fl.deleteFile();
                
                //std::cout << "save file: " << s->v_layers[j]->file_name << std::endl;
                //std::cout << "samplerate: " << s->v_layers[j]->samplerate << std::endl;
                //std::cout << "samples: " << s->v_layers[j]->audio_buffer->getNumSamples() << std::endl;
                
                juce::OutputStream *fs = new juce::FileOutputStream (fl); //will be deleted by writer?
                
                //if (fs->failedToOpen())
                  // std::cout << "fs->failedToOpen() " << std::endl;

                juce::AudioFormatWriter *writer = 0;
                
                std::string ext = get_file_ext (layer->file_name);
                ext = string_to_lower (ext);

                if (ext == "wav" || ext == "aiff" || ext == "aif")
                    writer = WavAudioFormat().createWriterFor (fs, layer->samplerate, 
                                                               1, //channels
                                                               32,//int bitsPerSample, 
                                                               StringPairArray(), 
                                                               0);
                
                if (ext == "flac")
                    writer = FlacAudioFormat().createWriterFor (fs, layer->samplerate, 
                                                                1, //channels
                                                                24,//int bitsPerSample, 
                                                                StringPairArray(), 
                                                                0);


                if (! writer)
                  {
                   delete fs;  //new
                   return;
                  }
                 
                if (! writer->writeFromAudioSampleBuffer (*layer->audio_buffer, 0, layer->audio_buffer->getNumSamples()))
                    std::cout << "NO write!\n";
                 
                delete writer;
 	           }
           } 
      }
}
*/


void CDrumKit::adapt() //used at Adapt button handler
{
  if (sample_counter == 0)
      return;

  if (kit_type != KIT_TYPE_DRUMLABOOH)
     return;

  if (is_dir_kit)
      return;

  //  std::cout << "CDrumKit::total_samples_size() - 1\n";

  for (size_t i = 0; i < 36; i++)
     {
      CDrumSample *s = a_samples[i];

      if (! s)
         continue;

      if (s->v_layers.size() == 0)
         continue;

      for (size_t j = 0; j < s->v_layers.size(); j++)
          {
           CDrumLayer *layer = 0;
           layer = s->v_layers.at(j);

           if (! layer)
              continue;

           if (! layer->is_formula)
              if (layer->audio_buffer)
                 {
                  juce::File fl (layer->file_name);
                  fl.deleteFile();

                  //std::cout << "save file: " << s->v_layers[j]->file_name << std::endl;
                  //std::cout << "samplerate: " << s->v_layers[j]->samplerate << std::endl;
                  //std::cout << "samples: " << s->v_layers[j]->audio_buffer->getNumSamples() << std::endl;

                  juce::OutputStream *fs = new juce::FileOutputStream (fl); //will be deleted by writer?

                  //if (fs->failedToOpen())
                       // std::cout << "fs->failedToOpen() " << std::endl;

                 juce::AudioFormatWriter *writer = 0;

                 std::string ext = get_file_ext (layer->file_name);
                 ext = string_to_lower (ext);

                 if (ext == "wav")
                    {
                     #if JUCE_MAJOR_VERSION >= 8

                     std::unique_ptr<juce::OutputStream> stream (fs);
                     writer = WavAudioFormat().createWriterFor (
                                                                stream,
                                                                juce::AudioFormatWriterOptions{}.withSampleRate (layer->samplerate)
                                                                                                .withNumChannels (1)
                                                                                                .withBitsPerSample (32)
                                                                                                .withQualityOptionIndex (0)).release();
                   #else
                    writer = WavAudioFormat().createWriterFor (fs, layer->samplerate,
                                                               1, //channels
                                                               32,//int bitsPerSample,
                                                               StringPairArray(),
                                                               0);
                  #endif
                 }
            else
            if (ext == "aiff" || ext == "aif")
               {
                #if JUCE_MAJOR_VERSION >= 8
                std::unique_ptr<juce::OutputStream> stream (fs);
                writer = AiffAudioFormat().createWriterFor (stream,
                                                            juce::AudioFormatWriterOptions{}.withSampleRate (layer->samplerate)
                                                                                            .withNumChannels (1)
                                                                                            .withBitsPerSample (24)
                                                                                            .withQualityOptionIndex (0)).release();
                #else
                writer = AiffAudioFormat().createWriterFor (fs, layer->samplerate,
                                                            1, //channels
                                                            24,//int bitsPerSample,
                                                            StringPairArray(),
                                                            0);
               #endif
              }
            else
            if (ext == "flac")
               {
                #if JUCE_MAJOR_VERSION >= 8
                std::unique_ptr<juce::OutputStream> stream (fs);
                writer = FlacAudioFormat().createWriterFor (stream,
                                                            juce::AudioFormatWriterOptions{}.withSampleRate (layer->samplerate)
                                                            .withNumChannels (1)
                                                            .withBitsPerSample (24)
                                                            .withQualityOptionIndex (0)).release();

               #else
               writer = FlacAudioFormat().createWriterFor (fs, layer->samplerate,
                                                           1, //channels
                                                           24,//int bitsPerSample,
                                                           StringPairArray(),
                                                           0);
              #endif
             }


         if (! writer)
            {
             #if JUCE_MAJOR_VERSION < 8
             delete fs;  //new
             #endif

             return;
            }

          if (! writer->writeFromAudioSampleBuffer (*layer->audio_buffer, 0, layer->audio_buffer->getNumSamples()))
             std::cout << "NO write!\n";

          delete writer;
        }
    }
  }
}



void CDrumKit::print()
{
  std::cout << "void CDrumKit::print() -- start\n";

  for (size_t i = 0; i < 36; i++)
      {
       if (a_samples[i]) 
           a_samples[i]->print();
      }

  std::cout << "samples count:" << sample_counter << "\n";
 std::cout << "void CDrumKit::print() -- end\n";
}


void CDrumKit::print_stats()
{
  std::cout << "void CDrumKit::print-stats() -- start\n";

  std::cout << "kitname: " << kit_name << "\n";

  for (size_t i = 0; i < 36; i++)
      {
       if (a_samples[i]) 
          a_samples[i]->print_stats();
      }

  std::cout << "void CDrumKit::print-stats() -- end\n";
}


CDrumKitsScanner::CDrumKitsScanner()
{
}


CDrumKitsScanner::~CDrumKitsScanner()
{
 /* for (size_t i = 0; i < v_scanned_kits.size(); i++)
      {
       delete v_scanned_kits[i];
      }*/
}



void CDrumKitsScanner::scan()
{
//  CPairFile pf;
   
  std::vector <std::string> v_kits_locations;

  v_kits_dirs.clear();
  v_kits_names.clear();
  map_kits.clear();

#if !defined(_WIN32) || !defined(_WIN64)

  v_kits_locations.push_back ("/usr/share/hydrogen/data/drumkits");
  v_kits_locations.push_back ("/usr/local/share/hydrogen/data/drumkits");
  v_kits_locations.push_back ("/usr/share/drmr/drumkits");
  v_kits_locations.push_back ("/usr/share/drumrox-kits");
  v_kits_locations.push_back ("/usr/share/drumlabooh-kits");
  v_kits_locations.push_back ("/usr/local/share/drumlabooh-kits");

  v_kits_locations.push_back (get_home_dir() + "/.hydrogen/data/drumkits");
  v_kits_locations.push_back (get_home_dir() + "/.drmr/drumkits");
  v_kits_locations.push_back (get_home_dir() + "/drumrox-kits");
  v_kits_locations.push_back (get_home_dir() + "/drumlabooh-kits");
  v_kits_locations.push_back (get_home_dir() + "/drum_sklad");
  v_kits_locations.push_back (get_home_dir() + "/drum_dirs");
  
  v_kits_locations.push_back (get_home_dir() + "/sfz-kits");
 
  
  std::string user_dirs_fname = get_home_dir() + "/.config/drumlabooh/user-dirs.txt";
  std::vector <std::string> v_user_dirs;
  
  if (file_exists (user_dirs_fname))
     {
      std::string user_dirs = string_file_load (user_dirs_fname);
      if (! user_dirs.empty())
         {
          v_user_dirs = split_string_to_vector (user_dirs, "\n", false);
          v_kits_locations.insert(v_kits_locations.end(), v_user_dirs.begin(), v_user_dirs.end());
         }
     
    }
  
  /*
  pf.load (get_home_dir() + "/.config/drumlabooh.conf");
  std::string user_dir = pf.get_string ("user_dir");
  
  std::cout << "user_dir: " << user_dir << std::endl;
  
  if (! user_dir.empty()) 
     v_kits_locations.push_back (user_dir);
     
  */
  
  
/*
  juce::File home_location = File::getSpecialLocation	(juce::File::SpecialLocationType::userHomeDirectory);
  const String & fnm = home_location.getFullPathName();
  std::string sfnm (fnm.toStdString());
  sfnm += "\\";
  */
#else

 // juce::File home_location = File::getSpecialLocation	(juce::File::SpecialLocationType::userHomeDirectory);


  v_kits_locations.push_back ("c:\\drum_sklad");
  v_kits_locations.push_back ("c:\\drum_dirs");
  v_kits_locations.push_back ("c:\\drumlabooh-kits");
  v_kits_locations.push_back ("c:\\sfz-kits");
  
  v_kits_locations.push_back ("d:\\drumlabooh-kits");
  v_kits_locations.push_back ("d:\\sfz-kits");
  v_kits_locations.push_back ("d:\\drum_dirs");
/*
  pf.load ("C:\\drumlabooh.conf");
  std::string user_dir = pf.get_string ("user_dir");
  
  
  if (! user_dir.empty()) 
     v_kits_locations.push_back (user_dir);
*/

  std::string user_dirs_fname = get_home_dir() + "C:\\drumlabooh\\user-dirs.txt";
  std::vector <std::string> v_user_dirs;
  
  if (file_exists (user_dirs_fname))
     {
      std::string user_dirs = string_file_load (user_dirs_fname);
      if (! user_dirs.empty())
         {
          v_user_dirs = split_string_to_vector (user_dirs, "\r\n", false);
          v_kits_locations.insert(v_kits_locations.end(), v_user_dirs.begin(), v_user_dirs.end());
         }
     
    }
  
  
  //v_kits_locations.push_back (get_home_dir() + "/.hydrogen/data/drumkits");

  juce::File home_location = File::getSpecialLocation (juce::File::SpecialLocationType::userHomeDirectory);
  const String & fnm = home_location.getFullPathName();
  std::string sfnm (fnm.toStdString());
  sfnm += "\\";
  sfnm += ".hydrogen\\data\\drumkits"; //for example. C://Users/test/.hydrogen/data/
  v_kits_locations.push_back (sfnm);

  v_kits_locations.push_back ("C:\\Program Files\\Hydrogen\\data\\drumkits");

  
  /*
  std::cout << "~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~" << std::endl;

  std::cout << get_home_dir() + "/.hydrogen/data/drumkits" << std::endl;

  std::cout << "~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~" << std::endl;
*/

#endif

  for (std::string i: v_kits_locations)
      {
       std::vector <std::string> v_kits_dirs_t = files_get_list (i);
       if (v_kits_dirs_t.size() > 0)
          v_kits_dirs.insert (v_kits_dirs.end(), v_kits_dirs_t.begin(), v_kits_dirs_t.end());
      }

  std::sort (v_kits_dirs.begin(), v_kits_dirs.end());
  v_kits_dirs.erase (std::unique (v_kits_dirs.begin(), v_kits_dirs.end() ), v_kits_dirs.end() );

  for (std::string kd: v_kits_dirs)
      {
       //cout << kd << endl;
       //cout << get_kit_name (kd + "/drumkit.xml") << endl;

       bool kit_exists = false;
       
       //входит ли в имя "drum-dirs"?
       
       if (is_kit_dir (kd))
       if (is_directory_safe (kd))  
          {
           std::string kit_name = get_last_part (kd);
           
           map_kits.insert (std::pair<std::string,std::string> (kit_name, kd));
           v_kits_names.push_back (kit_name);
           
           continue;
          }
       

       std::string fname = kd + "/drumkit.xml";

       if (file_exists (fname))
          kit_exists = true;
       else
           {
            fname = kd + "/drumkit.labooh"; //приоритет перед txt
            if (file_exists (fname))
               kit_exists = true;
            else
                {
                 fname = kd + "/drumkitq.txt";
                 if (file_exists (fname))
                    kit_exists = true;
                 else
                     {
                      fname = kd + "/drumkit.txt";
                      if (file_exists (fname))
                         kit_exists = true;
                      else
                          {
                           //ищем SFZ

                           fname = "";

                           std::vector <std::string> v = files_get_list (kd, ".sfz");
                           if (v.size() != 0)
                              fname = v[0];

                          if (file_exists (fname))
                             kit_exists = true;
                          }

                         
                    }

               }

       }
           


       if (kit_exists)
          {
           //get kit name here 
            
           std::string ext = get_file_ext (fname); 
           std::string kit_name; 
            
           if (ext == "txt")
               //get the last part of kd 
               kit_name = get_last_part (kd);
         
           if (ext == "labooh")
               //get the last part of kd 
               kit_name = get_last_part (kd);
            
           if (ext == "sfz")
               kit_name = get_last_part (kd);
              
           if (ext == "xml")
              {
               std::string fs = string_file_load (fname); 
               kit_name = get_string_between (fs, "<name>", "</name>");
              }
           
           if (! kit_name.empty())
              {
               map_kits.insert (std::pair<std::string,std::string> (kit_name, fname));
               v_kits_names.push_back (kit_name);
             //  std::cout << "ADD kit_name: " << kit_name << " |||| fname: " << fname << std::endl;
              }
          }

      }

      
  std::sort (v_kits_names.begin(), v_kits_names.end());  
}


void CDrumKitsScanner::print()
{
 /* for (size_t i = 0; i < v_scanned_kits.size(); i++)
     {
      std::cout << i << ": ";
      v_scanned_kits[i]->print_stats();
      std::cout << v_scanned_kits[i]->kit_name << std::endl;
     }*/
}


void CDrumSample::untrigger_sample (bool alt)
{
//  std::cout << "CDrumSample::UNtrigger_sample" << std::endl;
  active = false;
  
  if (! alt)
     current_layer = 0;
 // for (size_t i = 0; i < v_layers.size(); i++)
   //   v_layers[i]->sample_offset = 0;
}


void CDrumSample::trigger_sample (float vel)
{
//  std::cout << "CDrumSample::trigger_sample: " << name << std::endl;

  //v_layers[current_layer]->sample_offset = 0;

  active = true;
  velocity = vel;
  
  if (v_layers.size() > 1)
     {
  
      if (layer_index_mode == LAYER_INDEX_MODE_VEL || layer_index_mode == LAYER_INDEX_MODE_NOVELOCITY)
          current_layer = map_velo_to_layer_number (vel);

      if (layer_index_mode == LAYER_INDEX_MODE_RND)
          //current_layer = get_rnd (0, v_layers.size() - 1);//random layer
          current_layer = rnd_generator.next (0, v_layers.size() - 1);//random layer
          
      if (layer_index_mode == LAYER_INDEX_MODE_ROBIN)
         {
          robin_counter++;

          if (robin_counter == v_layers.size())
              robin_counter = 0;
            
          current_layer = robin_counter;
         }
      }
   else 
       current_layer = 0; //if layers count == 1

  //std::cout << "velo: " << velocity << " layer: " << current_layer << std::endl;

  v_layers[current_layer]->sample_offset = 0;
}


void CDrumSample::trigger_sample_uint_by_index (int vel, float velo)
{
  active = true;
  velocity = velo;

  v_layers[current_layer]->sample_offset = 0;
}



void CDrumSample::trigger_sample_uint (int vel, float velo)
{
  //v_layers[current_layer]->sample_offset = 0;

  active = true;
  velocity = velo;
  
  if (v_layers.size() > 1)
     {
      if (layer_index_mode == LAYER_INDEX_MODE_VEL || layer_index_mode == LAYER_INDEX_MODE_NOVELOCITY)
          current_layer = map_uint_velo_to_layer_number (vel);

      if (layer_index_mode == LAYER_INDEX_MODE_RND)
         // current_layer = get_rnd (0, v_layers.size() - 1);//random layer
          current_layer = rnd_generator.next (0, v_layers.size() - 1);//random layer
       
      if (layer_index_mode == LAYER_INDEX_MODE_ROBIN)
         {
          robin_counter++;

          if (robin_counter == v_layers.size())
              robin_counter = 0;
         
          current_layer = robin_counter;
         } 
      }
  else 
       current_layer = 0; //if layers count == 1

  //std::cout << "velo: " << velocity << " layer: " << current_layer << std::endl;

  if (current_layer < v_layers.size())
     v_layers[current_layer]->sample_offset = 0;
}


CDrumSample* CDrumKit::load_sample_to_index (size_t index, const std::string &fname, int sample_rate)
{
  //std::cout << "CDrumKit::load_sample_to_index: " << fname << " - at index: " << index << std::endl;
  
  if (! file_exists (fname))
      return 0;
      
  remove_sample_at_index (index);
  CDrumSample *s = new CDrumSample (sample_rate);
  
  if (! s)
      return 0;
  
  sample_counter++;
  
  s->add_layer();
  s->v_layers.back()->load (fname.c_str());
  
  //detect sample name
  
  std::string base_filename = fname.substr(fname.find_last_of("/") + 1);
  std::string::size_type const p (base_filename.find_last_of('.'));
  std::string file_without_extension = base_filename.substr(0, p);
  
  s->name = file_without_extension;
  
  if (mute_groups_auto)  
     {
      for (auto signature: v_auto_mute_signatures)
          {
           if (findStringIC (fname, signature))
              {
               s->mute_group = 7777;   
               break;  
              }   
         }    
    }

  s->slot_index = (int) index;
  a_samples[index] = s;

  //  std::cout << "CDrumKit::load_sample_to_index - end" << std::endl;
  
  return s;
}


void CDrumKit::remove_sample_at_index (size_t index)
{
  if (a_samples[index])  
     {
      delete a_samples[index];
      a_samples[index] = 0;
      sample_counter--;
     }
}
  

std::string CDrumKit::get_description()
{
  std::string result; 
  
  result = "Name: " + kit_name + "\n"; 
  
  if (kit_type == KIT_TYPE_DRUMLABOOH)
     result += "Type: Drumlabooh"; 
  
  if (kit_type == KIT_TYPE_QDRUMLABOOH)
     result += "Type: Drumlabooh quick"; 
  
  if (kit_type == KIT_TYPE_HYDROGEN)
     result += "Type: Hydrogen"; 

  if (kit_type == KIT_TYPE_SFZ)
     result += "Type: SFZ"; 
   
  result += "\n";
   
  result += "RAM used: ";
  
  result += bytes_to_file_size (total_samples_size());
  
  result += "\n";
   
  result += str_load_duration_msecs;  

  result += "\n";
  result += "***\n";

  return result;
}


void CDrumKit::setup_auto_mute()
{
  //std::cout << "CDrumKit::setup_auto_mute() - BEGIN\n";

  if (! mute_groups_auto)
     return;
   
  for (size_t i = 0; i < MAX_SAMPLES; i++)
      {
       CDrumSample *s = a_samples[i]; //point to the sample
       if (! s)  
          continue;
         
        // ПРЕДОХРАНИТЕЛЬ: если слоев нет вообще, даже не смотрим сигнатуры
       if (s->v_layers.empty())
          {
           std::cout << "[setup_auto_mute] sample " << i << " ('" << s->name << "') has EMPTY v_layers" << std::endl;
           continue; // переходим к следующему сэмплу
          }


       for (auto signature: v_auto_mute_signatures)
           {
            if (findStringIC (s->name, signature))
               {
                s->mute_group = 7777;   
                break;  
               } 

            if (findStringIC (s->v_layers[0]->file_name, signature))
               {
                s->mute_group = 7777;   
                break;  
               } 
          }    
      }   

     // std::cout << "CDrumKit::setup_auto_mute() - END\n";

}
  
  
void CDrumKit::rnd_set_rnd_seed (uint64_t seed)
{
  for (size_t i = 0; i < MAX_SAMPLES; i++)
      {
       CDrumSample *s = a_samples[i]; //point to the sample
       if (! s)  
          continue;
         
       s->rnd_generator.setSeed (seed);  
       s->dsp_rnd_generator.setSeed(seed + 0x9e3779b97f4a7c15ULL);
      }   
}
  
  

void  CDrumKit::load_actually()
{
//  std::cout << "CDrumKit::load_actually()  - 1 \n";

  for (size_t i = 0; i < MAX_SAMPLES; i++)
     {
      CDrumSample *s = a_samples[i];
      if (! s)
         continue;

  //     std::cout << "Sample name:" << s->get_name() << "\n";

      s->load_actually();
     }
     //std::cout << "CDrumKit::load_actually()  - 2 \n";
}


